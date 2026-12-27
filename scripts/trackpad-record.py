#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""How often libinput ignores a finger on a 2005 PowerBook's USB trackpad, for a help session with such a Mac.

  sudo python3 trackpad-record.py [SECONDS]                   counts for 60 seconds, writes no file
  sudo python3 trackpad-record.py --palm                      a resting palm and a finger, as counts per range
  sudo python3 trackpad-record.py --samples FILE [SECONDS]    also keeps the trackpad's samples, in FILE
  sudo python3 trackpad-record.py --minute                    a minute of fingers, said step by step, for a pointer that trembles
  python3 trackpad-record.py --read FILE                      says again what FILE shows

By itself it prints two counts for every minute and nothing else: THUMB_STATE_JAILED (touches ignored as a
resting thumb) and palms (touches ignored as a palm). libinput's words are counted as they go by; none is kept.

--palm first says on the screen what it counts and waits for a yes. The palm rests for 15 seconds, then one
finger points for 15. For each it prints how many samples fell into which range of pressure, height on the pad,
strongest sensor and number of sensors covered: no order, no times, no strokes, no file.

With --samples, three things side by side by the same clock: what the trackpad sends (every sensor, off the USB
bus with usbmon), what the kernel's driver makes of it (position, pressure, touch), and libinput's counts. It then
says where fingers were lost.

--minute does the same as --samples, with the steps on the screen, and keeps it in a file in /var/tmp that only root can read.

NOTHING THAT IS TYPED IS PRINTED OR WRITTEN, either way. The keyboard is part of the same USB device, and libinput
has to hear it to know that somebody is typing: its packets are dropped by their endpoint, its events are dropped
by their name. With --samples the seconds in which somebody typed are noted, without which keys or how many.

It changes nothing on the Mac and installs nothing. Delete this script, and FILE if there is one, and all is gone.
"""
import ctypes, fcntl, glob, gzip, json, os, re, select, struct, subprocess, sys, time

GEYSER2, OLDER = (0x214, 0x215, 0x216), (0x20E, 0x20F, 0x30A, 0x30B)


def text(path, default=""):
    try:
        with open(path, errors="replace") as f: return f.read().strip()
    except OSError: return default


def find():
    """The trackpad: its event device, its USB bus, address and endpoint, and what it is."""
    for d in sorted(glob.glob("/sys/class/input/event*")):
        if text(d + "/device/name") != "appletouch": continue
        itf = os.path.realpath(d + "/device/device"); usb = os.path.dirname(itf)
        ep = [int(text(e + "/bEndpointAddress"), 16) for e in glob.glob(itf + "/ep_*") if text(e + "/type") == "Interrupt"]
        keys = ["/dev/input/" + os.path.basename(k) for k in sorted(glob.glob("/sys/class/input/event*"))   # (those with a letter A)
                if int(text(k + "/device/capabilities/key", "0").split()[-1], 16) >> 30 & 1]
        return dict(event="/dev/input/" + os.path.basename(d), keys=keys, bus=int(text(usb + "/busnum")), dev=int(text(usb + "/devnum")),
                    ep=ep[0] & 15, product=int(text(usb + "/idProduct"), 16))
    sys.exit("No USB trackpad of the appletouch driver is in this Mac.")


def axis(f, code):
    """An axis as the driver has it now: value, lowest, highest, ..."""
    b = bytearray(24); fcntl.ioctl(f, 2 << (29 if os.uname().machine.startswith("ppc") else 30) | 24 << 16 | 0x45 << 8 | 0x40 + code, b); return struct.unpack("=6i", b)


def sensors(product, d):
    """A packet's sensors, X then Y, as appletouch.c orders them."""
    if product in GEYSER2:
        if len(d) < 64: return None
        return [d[19 + i // 2 * 3 + i % 2] for i in range(20)], [d[1 + i // 2 * 3 + i % 2] for i in range(9)], d[63] & 1
    if len(d) < 81: return None
    x = [d[5 * (i % 8) + (2, 4, 42, 44)[i // 8]] for i in range(26)]
    return x, [d[5 * (i % 8) + (1, 3)[i // 8]] for i in range(16)], d[80] & 1


def unwrap(rows):
    """The sensors run over (255, then 0), so only their changes count, as in the driver: the same rows as running sums."""
    out = []; old = at = None
    for r in rows:
        at = list(r) if at is None else [a + (n - o + 128) % 256 - 128 for a, n, o in zip(at, r, old)]; old = r; out.append(at)
    return out


class Bus:
    """usbmon's binary interface: (time, data) of the trackpad's own packets."""
    GETX = (4 << 29 if os.uname().machine.startswith("ppc") else 1 << 30) | (3 * ctypes.sizeof(ctypes.c_void_p)) << 16 | 0x92 << 8 | 10

    def __init__(self, pad):
        self.f = os.open("/dev/usbmon%d" % pad["bus"], os.O_RDONLY | os.O_NONBLOCK); self.pad = pad
        self.head, self.data = ctypes.create_string_buffer(64), ctypes.create_string_buffer(256)
        self.arg = (ctypes.c_void_p * 3)(ctypes.addressof(self.head), ctypes.addressof(self.data), 256)

    def read(self, most=400):
        """What has come, at most so many packets: on a busy Mac there is always one more."""
        for _ in range(most):
            try: fcntl.ioctl(self.f, self.GETX, self.arg)
            except BlockingIOError: return
            _, kind, _, ep, dev, _, _, _, sec, usec, status, _, n = struct.unpack("=QBBBBHBBqiiII", self.head.raw[:40])
            if dev != self.pad["dev"] or ep & 15 != self.pad["ep"] or not ep & 128: continue   # (the keyboard's: not looked into)
            if kind == 67: yield sec + usec / 1e6, status, self.data.raw[:n]                   # 67: a "C", a packet that has come

    def lost(self):
        """Packets that came faster than they were read, since this was last asked."""
        b = bytearray(8); fcntl.ioctl(self.f, (2 << 29 if os.uname().machine.startswith("ppc") else 2 << 30) | 8 << 16 | 0x92 << 8 | 3, b); return struct.unpack("=II", b)[1]


class Events:
    """The driver's events. The kernel keeps a quarter of a second for a reader, a pipe many seconds: so cat reads them."""
    SIZE = struct.calcsize("llHHi")

    def __init__(self, pad):
        self.p = subprocess.Popen(["cat", pad["event"]], stdout=subprocess.PIPE, bufsize=0); self.f = self.p.stdout; self.rest = b""; self.lost = 0; os.set_blocking(self.f.fileno(), False)

    def read(self):
        b = self.rest + (self.f.read(65536) or b""); n = len(b) // self.SIZE * self.SIZE; self.rest = b[n:]
        for i in range(0, n, self.SIZE):
            e = struct.unpack_from("llHHi", b, i); self.lost += e[2:4] == (0, 3); yield e   # (0, 3: SYN_DROPPED)

    def end(self): self.p.terminate(); self.p.wait()


def libinput(pad):
    args = ["libinput", "debug-events", "--verbose"]
    for d in [pad["event"]] + pad["keys"]: args += ["--device", d]
    p = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, bufsize=0); os.set_blocking(p.stdout.fileno(), False); b = b""; end = time.time() + 30
    while b.count(b"DEVICE_ADDED") < len(args) // 2 - 1:   # (it listens once it has named every device)
        if p.poll() is not None or time.time() > end: p.kill(); sys.exit("libinput doesn't start. Is this run with sudo?")
        select.select([p.stdout], [], [], .5); b += p.stdout.read(65536) or b""
    return p


THUMB, PALM = re.compile(rb"(?:\xe2\x86\x92|->) THUMB_STATE_JAILED\s*$"), re.compile(rb"palm: touch \d+ .*palm detected")


def count(seconds):
    li = libinput(find()); start = time.time(); tail = b""; n = {}
    print("Counting for %d seconds. Use the trackpad as usual." % seconds, flush=True)
    try:
        while time.time() < start + seconds and li.poll() is None:
            if not select.select([li.stdout], [], [], .5)[0]: continue
            m = int((time.time() - start) // 60); *lines, tail = (tail + (li.stdout.read(65536) or b"")).split(b"\n"); c = n.setdefault(m, [0, 0])
            for l in lines: c[0] += bool(THUMB.search(l)); c[1] += bool(PALM.search(l))
        if li.poll() is not None: sys.exit("libinput stopped by itself (%s). Is this run with sudo?" % li.returncode)
    except KeyboardInterrupt: pass
    finally: li.terminate(); li.wait()
    for m in range(int(max(time.time() - start - 1, 0) // 60) + 1): print("minute %d: THUMB_STATE_JAILED %d, palms %d" % (m + 1, *n.get(m, (0, 0))))


ASK = """This measures how your palm rests on the trackpad, so that G4 Linux can tell it from a finger.
It takes 15 seconds with your palm, then 15 seconds with one finger.

It counts, for the palm and for the finger:
  how hard the trackpad feels it, how high or low it lies, how strong the strongest
  sensor is, and how many sensors it covers.
It prints these counts here, on the screen, where whoever shares this session sees them.

It does not record what you type, where the pointer goes, the way you move, or when.
It writes no file.
"""
RANGES = (("pressure (0 to 300)", 30), ("height (0 top, 100 bottom)", 5), ("strongest sensor (0 to 255)", 20), ("sensors across", 1), ("sensors down", 1))


def palm(seconds=15):
    """Counts per range, for a resting palm and for a finger."""
    print(ASK)
    if input("Type yes to begin, anything else to leave: ").strip().lower() != "yes": print("Nothing was measured."); return
    pad = find(); bus = Bus(pad); older = pad["product"] not in GEYSER2; rows = 16 if older else 9
    for what, how in (("palm", "Rest your palm on the trackpad as you do when you type or pause, and leave it there."), ("finger", "Now one finger: move the pointer about with it, until I say so.")):
        input("\n%s\nPress Return when it's there: " % how); got = []; ev = Events(pad); n = [{} for _ in RANGES]
        with open(pad["event"], "rb") as f: now = {k: axis(f, k)[0] for k in (1, 24)}
        for _ in bus.read(4000): pass   # (what came before)
        end = time.time() + seconds
        while time.time() < end:
            select.select([bus.f, ev.f], [], [], .5)
            for _, status, d in bus.read():
                v = sensors(pad["product"], d) if not status else None
                if v: got.append(v[0] + v[1])
            for _, _, ty, code, val in ev.read():
                if ty == 3: now[code] = val
                elif ty == 0 and now[24]: put(n, 0, now[24]); put(n, 1, max(0, min(100, round((now[1] / 43 - 4) / (rows - 1) * 100))))
        ev.end(); there = len(got); input("Thank you. Lift it off the trackpad, then press Return: ")
        for _ in bus.read(8000): pass
        time.sleep(1)
        for _, status, d in bus.read(4000):   # (the pad with nothing on it: every sensor's own value)
            v = sensors(pad["product"], d) if not status else None
            if v: got.append(v[0] + v[1])
        nx = 26 if older else 20; got = unwrap(got); low = [sorted(c)[len(c) // 2] for c in zip(*got[-40:])] if got else []
        for g in got[:there]:
            v = [a - b for a, b in zip(g, low)]
            if max(v) >= 10: put(n, 2, max(v)); put(n, 3, sum(k >= 10 for k in v[:nx])); put(n, 4, sum(k >= 10 for k in v[nx:]))
        del got; print("\n%s, trackpad 05ac:%04x" % (what, pad["product"]))
        for (name, step), c in zip(RANGES, n):
            print("  %-28s %s" % (name, "  ".join("%s: %d" % (k * step if step == 1 else "%d-%d" % (k * step, k * step + step - 1), c[k]) for k in sorted(c)) or "nothing"))


def put(n, which, value):
    k = value // RANGES[which][1]; n[which][k] = n[which].get(k, 0) + 1


MINUTE = """This takes a minute. It finds out why the pointer trembles.

It records where your finger is on the trackpad, and what the trackpad's own
sensors say. It does NOT record what you type, only that something was typed,
and nothing of what is on the screen. It's one file in /var/tmp that only an
administrator of this Mac can read. The G4 Linux team reads it through your
help session.

You'll be told what to do, a step every ten seconds. Take a second or two to
change over. Keep the pointer over this window all the time.
"""
STEPS = (("hands off", "Take your hands off the trackpad.", 5),
         ("still, middle", "1 of 6. Lay ONE finger in the middle of the trackpad and keep it still.", 10),
         ("still, corner", "2 of 6. Now near a corner of the trackpad. Keep it still.", 10),
         ("slow line", "3 of 6. Draw one straight line across the trackpad, very slowly.", 10),
         ("slow circles", "4 of 6. Slow circles.", 10),
         ("clicks", "5 of 6. Keep the finger moving, and press the button five times.", 10),
         ("hands off", "6 of 6. Take your hands off the trackpad.", 10))


def minute():
    print(MINUTE); pad = find()
    for again in 0, 1:
        try: os.close(Bus(pad).f); break
        except PermissionError: sys.exit("This has to be run with sudo.")
        except OSError as e:   # (built into G4 Linux's kernels; a module in others)
            if again: sys.exit("This kernel doesn't let the trackpad's sensors be read (%s). Nothing was recorded." % e.strerror)
            subprocess.run(["modprobe", "usbmon"], stderr=subprocess.DEVNULL); time.sleep(1)
    input("Press Return to begin, or Control and C to leave: "); print("Getting ready ...", flush=True)
    path = "/var/tmp/trackpad-minute-%s.json.gz" % time.strftime("%Y%m%d-%H%M%S"); rec = record(sum(s[2] for s in STEPS), path, STEPS)
    print("\nThat's all, thank you!" if len(rec["raw"]) > 1000 else "\nThe trackpad sent hardly any samples (%d). Please tell us so." % len(rec["raw"]))


def record(seconds, path, steps=()):
    pad = find()
    with open(pad["event"], "rb") as f: absinfo = {n: axis(f, a)[1:4] for n, a in (("x", 0), ("y", 1), ("pressure", 24))}
    rec = dict(version=1, seconds=seconds, product="%04x" % pad["product"], model=text("/proc/device-tree/model").strip("\0"), kernel=os.uname().release,
               ranges=absinfo, threshold=text("/sys/module/appletouch/parameters/threshold"), raw=[], driver=[], libinput=[], typing=[], usb=[])
    li = libinput(pad); bus = None   # (libinput first: it takes a while to listen)
    try: bus = Bus(pad)
    except OSError as e: rec["no_usbmon"] = str(e)
    ev = Events(pad); start = time.time(); tail = b""; now = {}; typed = set(); shown = -1; packets = []
    ends = [sum(s[2] for s in steps[:i + 1]) for i in range(len(steps))]; rec["steps"] = [[s[0], e - s[2], e] for s, e in zip(steps, ends)]; told = -1, 0
    if not steps: print("Recording for %d seconds. Use the trackpad as usual, also low on the pad and slowly." % seconds, flush=True)
    try:
        while time.time() < start + seconds:
            select.select([x for x in (bus and bus.f, ev.f, li.stdout) if x is not None], [], [], .1 if steps else .5); t = time.time() - start
            if steps and t < ends[-1]:
                k = next(i for i, e in enumerate(ends) if t < e); left = int(ends[k] - t) + 1
                if k != told[0]: print("\n\n%s\n   " % steps[k][1], end="")
                if (k, left) != told: print(left, end=" ", flush=True); told = k, left
            for when, status, d in bus.read() if bus else ():
                if not status and len(d) >= 64: packets.append((when, d))
                else: rec["usb"].append([round(when - start, 3), status, len(d)])
            for s, us, ty, code, v in ev.read():
                if ty == 0: rec["driver"].append([round(s + us / 1e6 - start, 3), *(now.get(k, 0) for k in ((3, 0), (3, 1), (3, 24), (1, 330), (1, 272)))])
                else: now[ty, code] = v
            tail += li.stdout.read(65536) or b""
            *lines, tail = tail.split(b"\n")
            for l in lines:   # of libinput's words only what is counted here: no line is kept
                if b"KEYBOARD_KEY" in l: typed.add(int(t))
                elif b"POINTER_MOTION" in l or b"POINTER_SCROLL" in l: rec["libinput"].append([round(t, 2), "moves"])
                elif THUMB.search(l): rec["libinput"].append([round(t, 2), "thumb"])
                elif PALM.search(l): rec["libinput"].append([round(t, 2), "palm"])
                elif b"pressure: begin touch" in l: rec["libinput"].append([round(t, 2), "begins"])
            if not steps and int(t) // 10 != shown: shown = int(t) // 10; print("  %d s" % (shown * 10), flush=True)
    except KeyboardInterrupt: rec["seconds"] = round(time.time() - start, 1)
    finally: ev.end(); li.terminate(); li.wait()
    rec["driver_lost"] = ev.lost; rec["typing"] = sorted(typed); rec["lost"] = bus.lost() if bus else 0
    rec["raw"] = [[round(when - start, 3), *v] for when, d in packets if (v := sensors(pad["product"], d))]
    whole = json.dumps(rec, separators=(",", ":")).encode()   # (in one piece: json.dump is many times slower)
    with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as f, gzip.open(f, "wb", 6) as z: z.write(whole)
    print("%sWritten to %s (%d KB)." % ("\n\n" if steps else "", path, os.path.getsize(path) // 1024 + 1))
    return rec


def fingers(raw):
    """Times a finger lay there by the sensors alone: [start, end, strongest, rows], whatever the driver thought.
    A sensor's base is its lowest value in the 10 seconds around it."""
    if not raw: return []
    n = len(raw); w = max(1, int(5 * n / max(raw[-1][0] - raw[0][0], 1))); flat = unwrap([r[1] + r[2] for r in raw]); base = []
    step = max(1, w // 10); low = [[min(c) for c in zip(*flat[i:i + step])] for i in range(0, n, step)]
    for i in range(len(low)): base.append([min(c) for c in zip(*low[max(0, i - 10):i + 11])])
    out = []; on = None; nx = len(raw[0][1])
    for i, r in enumerate(raw):
        v = [a - b for a, b in zip(flat[i], base[i // step])]; x, y = max(v[:nx]), max(v[nx:]); there = x >= 10 and y >= 10
        if there:
            c = sum(k * q for k, q in enumerate(v[nx:])) / max(1, sum(v[nx:]))
            if on is None: on = [r[0], r[0], 0, c]
            on[1] = r[0]; on[2] = max(on[2], min(x, y))
        elif on is not None and r[0] - on[1] > .06:
            if on[1] - on[0] >= .08: out.append(on)
            on = None
    if on is not None and on[1] - on[0] >= .08: out.append(on)
    return out


def report(rec):
    m = max(rec["seconds"], 1) / 60; li = rec["libinput"]; c = lambda k: sum(1 for e in li if e[1] == k)
    print("\n%s, trackpad 05ac:%s, kernel %s" % (rec["model"], rec["product"], rec["kernel"]))
    print("the driver says it reaches: x %d to %d, y %d to %d; threshold %s" % (*rec["ranges"]["x"][:2], *rec["ranges"]["y"][:2], rec["threshold"] or "?"))
    d = [e for e in rec["driver"] if e[4]]
    if d: print("positions really seen:     x %d to %d, y %d to %d; pressure %d to %d" % (min(e[1] for e in d), max(e[1] for e in d), min(e[2] for e in d), max(e[2] for e in d), min(e[3] for e in d), max(e[3] for e in d)))
    print("\nTHUMB_STATE_JAILED         %5.1f a minute  (fingers ignored as a resting thumb)" % (c("thumb") / m))
    print("touches libinput began     %5.1f a minute, of them palms %.1f; seconds with typing: %d" % (c("begins") / m, c("palm") / m, len(rec["typing"])))
    if not rec["raw"]: print("no samples from the USB bus: %s" % rec.get("no_usbmon", "the trackpad sent none")); return
    raw = rec["raw"]; gaps = [(round(a[0], 1), round(b[0] - a[0], 1)) for a, b in zip(raw, raw[1:]) if b[0] - a[0] > .5]
    print("samples from the trackpad  %5.1f a second; pauses over half a second: %s; USB errors: %d; not kept up with: %d and %d" % (len(raw) / max(raw[-1][0] - raw[0][0], .1), gaps[:8] or "none", len(rec["usb"]), rec.get("lost", 0), rec.get("driver_lost", 0)))
    f = fingers(raw); lost = []; idle = []; di = 0
    at = sorted([x[0] for x in li if x[1] == "begins"] + [1e9]); thumbs = {}      # (the two clocks may differ by a few tenths of a second on a busy Mac: each to the nearest finger)
    for t in [x[0] for x in li if x[1] == "thumb"]:
        if f: thumbs[min(range(len(f)), key=lambda i: abs(f[i][0] - t))] = t
    for i, (s, e, peak, row) in enumerate(f):
        got = [x[0] for x in rec["driver"] if s - .02 <= x[0] <= e + .1 and x[4]]; t = thumbs.get(i); mv = t and [x for x in li if x[1] == "moves" and t < x[0] < next(b for b in at if b > t + .05)]
        if not got: lost.append((round(s, 1), round(e - s, 2), peak, round(row, 1)))
        elif t and not mv: idle.append((round(s, 1), round(e - s, 2), peak, round(row, 1)))
    print("fingers by the sensors     %d; the driver never saw %d of them, libinput ignored %d as a thumb" % (len(f), len(lost), len(idle)))
    for n, l in (("never seen by the driver", lost), ("ignored as a thumb", idle)):
        for x in l[:12]: print("  %s: at %.1f s, for %.2f s, strength %d, row %.1f" % (n, *x))
    on = [e for e in rec["driver"] if e[4]]; ghosts = sum(1 for e in on if not any(s - .1 <= e[0] <= t + .2 for s, t, *_ in f))
    print("samples with a finger by the driver and none by the sensors: %d of %d" % (ghosts, len(on)))


if __name__ == "__main__":
    a = sys.argv[1:]
    if a and a[0] in ("-h", "--help"): print(__doc__)
    elif a[:1] == ["--read"] and len(a) == 2:
        with gzip.open(a[1], "rt") as f: report(json.load(f))
    elif a[:1] == ["--samples"] and len(a) in (2, 3):
        if os.path.lexists(a[1]): sys.exit("%s is there already." % a[1])
        report(record(float(a[2]) if len(a) == 3 else 60, a[1]))
    elif a == ["--palm"]: palm()
    elif a == ["--minute"]: minute()
    elif len(a) < 2 and not a[:1] == ["--samples"]: count(float(a[0]) if a else 60)
    else: sys.exit(__doc__)
