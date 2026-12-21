#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""vram-look: does a 32 MB Radeon spend its time moving pictures in and out of its memory?

For a Mac with a Radeon 7000 to 9200 and 32 MB (Mac mini, iBook G4), on G4 Linux as it is:
nothing to install. X believes such a card has 128 MB, and keeps every program's pictures
on it. This measures the desktop as it is, then with that turned off, and compares them.

  1. System Settings: turn Smooth effects off. Close other programs.
  2. python3 vram-look.py before         about two minutes: leave the Mac alone meanwhile
  3. sudo python3 vram-look.py on        adds one settings file; then restart the Mac
  4. python3 vram-look.py after          the same again, and what changed
  5. sudo python3 vram-look.py off       takes the file away; then restart the Mac

Send ~/vram-look.txt, and say what the desktop felt like in between. Nothing is sent by
itself. If the screen goes wrong after step 3: start the Mac, choose Graphics, then Safe
graphics, in the start-up menu, log in, and do step 5.
"""
import ctypes as C, fcntl, glob, json, os, platform, re, signal, statistics, struct, subprocess, sys, tempfile, time

CONF = os.environ.get("VRAM_LOOK_CONF", "/etc/X11/xorg.conf.d/90-vram-look.conf")
LOG = os.environ.get("VRAM_LOOK_LOG", "/var/log/Xorg.0.log")
HOME = os.path.expanduser("~")
SECONDS = float(os.environ.get("VRAM_LOOK_SECONDS", "4"))
MB = 1 << 20
TESTS = [("many", "Many big pictures (36 MB)", "MB/s"), ("few", "A few small pictures", "MB/s"),
         ("window", "A window redrawn", "a second"), ("gears", "glxgears", "a second"),
         ("effects", "Smooth effects, two windows moving", "ms a frame")]


# ---- The kernel's own counts ----

def ioctl_number(nr, size):     # _IOWR('d', 0x40 + nr, size): PowerPC has its own form
    way = 6 << 29 if platform.machine().startswith("ppc") else 3 << 30
    return way | size << 16 | ord("d") << 8 | 0x40 + nr


class Card:
    def __init__(self):
        self.fd = None
        for p in sorted(glob.glob("/dev/dri/renderD*")) + sorted(glob.glob("/dev/dri/card*")):
            try:
                self.fd = os.open(p, os.O_RDWR | os.O_CLOEXEC)
                self.sizes()
                return
            except OSError:
                if self.fd is not None:
                    os.close(self.fd)
                self.fd = None

    def sizes(self):            # DRM_RADEON_GEM_INFO: the bus's memory, the card's, and what it calls visible
        return struct.unpack("=QQQ", fcntl.ioctl(self.fd, ioctl_number(0x1c, 24), bytes(24)))

    def info(self, what):       # DRM_RADEON_INFO: 0x1d bytes moved so far, 0x1e of the card's memory in use
        if self.fd is None:
            return None
        v = C.c_uint64(0)
        try:
            fcntl.ioctl(self.fd, ioctl_number(0x27, 16), struct.pack("=IIQ", what, 0, C.addressof(v)))
        except OSError:
            return None
        return v.value


# ---- X, through its own library ----

class X:
    def __init__(self):
        self.l = l = C.CDLL("libX11.so.6")
        P, U, I = C.c_void_p, C.c_ulong, C.c_int
        for f, r, a in (("XOpenDisplay", P, [C.c_char_p]), ("XDefaultRootWindow", U, [P]), ("XDefaultScreen", I, [P]),
                        ("XDefaultDepth", I, [P, I]), ("XDisplayWidth", I, [P, I]), ("XDisplayHeight", I, [P, I]),
                        ("XCreatePixmap", U, [P, U, C.c_uint, C.c_uint, C.c_uint]), ("XFreePixmap", I, [P, U]),
                        ("XCreateGC", P, [P, U, U, P]), ("XSetForeground", I, [P, P, U]),
                        ("XFillRectangle", I, [P, U, P, I, I, C.c_uint, C.c_uint]),
                        ("XCopyArea", I, [P, U, U, P, I, I, C.c_uint, C.c_uint, I, I]),
                        ("XGetImage", P, [P, U, I, I, C.c_uint, C.c_uint, U, I]),
                        ("XCreateSimpleWindow", U, [P, U, I, I, C.c_uint, C.c_uint, C.c_uint, U, U]),
                        ("XChangeWindowAttributes", I, [P, U, U, P]), ("XMapRaised", I, [P, U]),
                        ("XMoveWindow", I, [P, U, I, I]), ("XDestroyWindow", I, [P, U]), ("XSync", I, [P, I]),
                        ("XInternAtom", U, [P, C.c_char_p, I]), ("XGetSelectionOwner", U, [P, U]), ("XFree", I, [P])):
            g = getattr(l, f)
            g.restype, g.argtypes = r, a
        self.d = l.XOpenDisplay(None)
        if not self.d:
            sys.exit("vram-look: run it on the desktop, in Terminal (no display here).")
        s = l.XDefaultScreen(self.d)
        self.root, self.depth = l.XDefaultRootWindow(self.d), l.XDefaultDepth(self.d, s)
        self.w, self.h = l.XDisplayWidth(self.d, s), l.XDisplayHeight(self.d, s)
        self.gc = l.XCreateGC(self.d, self.root, 0, None)

    def pixmap(self, w, h, colour):
        p = self.l.XCreatePixmap(self.d, self.root, w, h, self.depth)
        self.fill(p, colour, 0, 0, w, h)
        return p

    def fill(self, to, colour, x, y, w, h):
        self.l.XSetForeground(self.d, self.gc, colour)
        self.l.XFillRectangle(self.d, to, self.gc, x, y, w, h)

    def copy(self, a, b, w, h):
        self.l.XCopyArea(self.d, a, b, self.gc, 0, 0, w, h, 0, 0)

    def done(self, on):         # the chip has finished: one pixel read back
        im = self.l.XGetImage(self.d, on, 0, 0, 1, 1, 0xffffffff, 2)
        if im:
            self.l.XFree(im)    # (a pixel: its few bytes of data are left)

    def window(self, x, y, w, h, colour):
        win = self.l.XCreateSimpleWindow(self.d, self.root, x, y, w, h, 0, 0, colour)

        class Attributes(C.Structure):      # XSetWindowAttributes
            _fields_ = [("a", C.c_ulong * 4), ("b", C.c_int * 3), ("c", C.c_ulong * 2), ("save_under", C.c_int),
                        ("d", C.c_long * 2), ("override_redirect", C.c_int), ("e", C.c_ulong * 2)]
        at = Attributes()
        at.override_redirect = 1            # (no frame, and the window manager leaves it be)
        self.l.XChangeWindowAttributes(self.d, win, 1 << 9, C.byref(at))
        self.l.XMapRaised(self.d, win)
        return win

    def composited(self):
        return bool(self.l.XGetSelectionOwner(self.d, self.l.XInternAtom(self.d, b"_NET_WM_CM_S0", 0)))


# ---- The five tests: each gives its speed ----

def copies(x, n, w, h):         # N pictures of a size, each copied to the next, round and round
    p = [x.pixmap(w, h, 0x203040 * (i + 1) & 0xffffff) for i in range(n)]
    x.done(p[0])
    k, t0 = 0, time.monotonic()
    while time.monotonic() - t0 < SECONDS:
        for _ in range(n):
            x.copy(p[k % n], p[(k + 1) % n], w, h)
            k += 1
        x.done(p[k % n])
    r = k * w * h * 4 / MB / (time.monotonic() - t0)
    for q in p:
        x.l.XFreePixmap(x.d, q)
    x.l.XSync(x.d, 0)
    return r


def many(x):
    return copies(x, 12, 1024, 768)


def few(x):
    return copies(x, 4, 256, 256)


def window(x):                  # as programs do: drawn in a picture of its own, then copied to the window
    w, h = 800, 600
    win, back = x.window((x.w - w) // 2, (x.h - h) // 2, w, h, 0xffffff), x.pixmap(w, h, 0xffffff)
    n, t0 = 0, time.monotonic()
    while time.monotonic() - t0 < SECONDS:
        x.fill(back, 0xffffff, 0, 0, w, h)
        for i in range(60):
            x.fill(back, 0x334455 + i * 0x010203, 10 + i * 13 % 700, (i * 10 + n) % 590, 70, 7)
        x.copy(back, win, w, h)
        x.done(win)
        n += 1
    r = n / (time.monotonic() - t0)
    x.l.XDestroyWindow(x.d, win)
    x.l.XFreePixmap(x.d, back)
    x.l.XSync(x.d, 0)
    return r


def stop(p):                    # a program of ours, and only that one
    if p.poll() is None:
        p.send_signal(signal.SIGTERM)
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()


def gears(x):
    with tempfile.TemporaryFile("w+") as out:
        p = subprocess.Popen(["glxgears"], stdout=out, stderr=subprocess.DEVNULL)
        time.sleep(max(11, SECONDS))      # (it says its speed every five seconds)
        stop(p)
        out.seek(0)
        f = [float(m) for m in re.findall(r"= ([0-9.]+) FPS", out.read())]
    return f[-1] if f else None


def effects(x):
    with tempfile.TemporaryDirectory(prefix="vram-look.", dir="/var/tmp") as home, tempfile.TemporaryFile("w+") as out:
        a, b = x.window(40, 60, 800, 600, 0x4070c0), x.window(200, 140, 800, 600, 0xc07040)
        p = subprocess.Popen([os.environ.get("VRAM_LOOK_COMPOSITOR", "g4-compositor"), "--debug"], stdout=out, stderr=out,
                             env=dict(os.environ, HOME=home), start_new_session=True)
        try:
            t0 = time.monotonic()
            while time.monotonic() - t0 < max(20, 5 * SECONDS) and p.poll() is None:
                t = time.monotonic() - t0
                x.l.XMoveWindow(x.d, a, 40 + int(t * 90) % 200, 60)
                x.l.XMoveWindow(x.d, b, 200, 140 + int(t * 70) % 100)
                x.l.XSync(x.d, 0)
                time.sleep(0.03)
            ended = p.poll()
        finally:
            stop(p)
            for w in (a, b):
                x.l.XDestroyWindow(x.d, w)
            x.l.XSync(x.d, 0)
        out.seek(0)
        said = out.read()
    ms = [sum(map(float, m)) for m in re.findall(r"copying ([0-9.]+) ms .*?drawing ([0-9.]+) ms, swapping ([0-9.]+) ms", said)]
    ms += [float(m) for m in re.findall(r"drawing ([0-9.]+) ms a frame", said)]
    if ended is not None or not ms:
        print("      g4-compositor said:", said.strip()[-300:])
        return None
    return statistics.median(ms)


# ---- Measuring, and comparing ----

def kept_on_card():             # what X's driver decided, from its log
    try:
        m = re.findall(r"EXA: Driver will (not )?allow EXA pixmaps", open(LOG, errors="replace").read())
    except OSError:
        return None
    return None if not m else m[-1] == ""


def measure(when):
    card, x = Card(), X()
    if x.composited():
        sys.exit("vram-look: turn Smooth effects off first (System Settings, Desktop & Dock): it starts them itself.")
    kept = kept_on_card()
    if when == "after" and kept is not False:
        sys.exit("vram-look: the setting isn't in use yet: sudo python3 vram-look.py on, then restart the Mac.")
    if when == "before" and kept is False:
        sys.exit("vram-look: X already keeps its pictures off this card: there is nothing to compare here.")
    got = {"when": when, "screen": [x.w, x.h], "kept": kept, "sizes": card.sizes() if card.fd is not None else None}
    if got["sizes"]:
        print("The card has %d MB; the kernel calls %d MB visible." % (got["sizes"][1] // MB, got["sizes"][2] // MB))
        if got["sizes"][1] > 40 * MB:
            print("(This is about cards with 32 MB: on this one nothing should change.)")
    else:
        print("The kernel's counts can't be read here: speeds only.")
    for name, title, unit in TESTS:
        print("   %s..." % title, flush=True)
        m0, t0 = card.info(0x1d), time.monotonic()
        try:
            f = globals()[name]
            v = f(x) if name in ("gears", "effects") else statistics.median(f(x) for _ in range(3))
        except FileNotFoundError:
            v = None
        m1, t = card.info(0x1d), time.monotonic() - t0
        got[name] = {"value": v, "moved": None if m0 is None or m1 is None else (m1 - m0) / MB / t}
    json.dump(got, open(HOME + "/.vram-look-%s.json" % when, "w"))
    return got


def verdict(b, a):              # what the numbers say about the idea; the thresholds were chosen beforehand
    def faster(n):              # above 1: better after
        v, w = b[n]["value"], a[n]["value"]
        return None if not v or not w else (v / w if n == "effects" else w / v)
    out, fx, mb, ma = [], faster("effects"), b["effects"]["moved"], a["effects"]["moved"]
    if mb is None or ma is None:
        out.append("How much was moved isn't known: the speeds alone can't show why.")
    elif mb < 5:
        out.append("DISPROVED: with the effects on, only %.1f MB a second was being moved to begin with." % mb)
    elif ma > mb / 2:
        out.append("DISPROVED: the setting didn't stop the moving (%.0f, then %.0f MB a second)." % (mb, ma))
    elif fx is None:
        out.append("The moving stopped, but the effects didn't run both times: nothing to say about their speed.")
    elif fx < 1.25:
        out.append("DISPROVED as the cause of slow effects: the moving stopped (%.0f, then %.0f MB a second), and they are no faster." % (mb, ma))
    else:
        out.append("It fits: the moving stopped (%.0f, then %.0f MB a second) and the effects are %.1f times as fast." % (mb, ma, fx))
    for n, t in (("few", "small pictures"), ("window", "a window's redrawing")):
        f = faster(n)
        if f and f < 0.7:
            out.append("The price: %s at %d%% of the speed." % (t, 100 * f))
    return out


def report(b, a):
    lines = ["vram-look, %s, screen %dx%d" % (time.strftime("%Y-%m-%d"), *b["screen"])]
    if b["sizes"]:
        lines.append("card %d MB, called visible %d MB" % (b["sizes"][1] // MB, b["sizes"][2] // MB))
    lines.append("%-36s %22s %22s" % ("", "before", "after" if a else ""))

    def cell(r):
        return ("-" if r["value"] is None else "%.1f" % r["value"]) + ("" if r["moved"] is None else " (%.1f MB/s)" % r["moved"])
    for n, t, u in TESTS:
        lines.append("%-36s %22s %22s" % ("%s, %s" % (t, u) if len(t) + len(u) < 35 else t, cell(b[n]), cell(a[n]) if a else ""))
    lines.append("(In brackets: how much the kernel moved in and out of the card's memory.)")
    if a:
        lines += verdict(b, a)
    text = "\n".join(lines) + "\n"
    open(HOME + "/vram-look.txt", "w").write(text)
    print("\n" + text + "\nSaved: %s/vram-look.txt" % HOME)


def main():
    what = sys.argv[1] if len(sys.argv) == 2 else ""
    if what in ("on", "off") and os.geteuid():
        sys.exit("vram-look: sudo python3 vram-look.py " + what)
    if what in ("before", "after") and not os.geteuid():
        sys.exit("vram-look: this one without sudo.")
    if what == "on":
        with open(CONF, "w") as f:
            f.write('# A test (vram-look.py): X keeps pictures off a Radeon with little memory. Delete it to undo.\n'
                    'Section "OutputClass"\n\tIdentifier "vram-look"\n\tMatchDriver "radeon"\n\tOption "EXAPixmaps" "off"\nEndSection\n')
        print("On. Restart the Mac, then: python3 vram-look.py after")
    elif what == "off":
        if os.path.exists(CONF):
            os.unlink(CONF)
        print("Off: the Mac is as it was. Restart it.")
    elif what == "before":
        report(measure("before"), None)
        print("Next: sudo python3 vram-look.py on, then restart the Mac.")
    elif what == "after":
        try:
            b = json.load(open(HOME + "/.vram-look-before.json"))
        except (OSError, ValueError):
            sys.exit("vram-look: 'before' comes first.")
        report(b, measure("after"))
        print("Last: sudo python3 vram-look.py off, then restart the Mac.")
    else:
        print(__doc__)


if __name__ == "__main__":
    main()
