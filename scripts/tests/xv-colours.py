#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The colours of a film as the X driver's texture adaptors show them, for films in BT.601 and in BT.709 (most from the web): 32 flat colours, read back from the screen. On a Mac's desktop with 24 bits, nobody touching it.

  xv-colours.py           each adaptor: mpv with a film of each kind over the whole screen (it asks for BT.709 by itself); then two programs with a film of each kind at a time, one made smaller and larger, half covered and bare again;
                          and a port whose last user wanted BT.709, for one who asks for nothing and has to get BT.601
  VO=x11 xv-colours.py    only mpv, without an adaptor, to compare

A film in BT.709 needs the port attribute XV_ITURBT_709: GeForce FX and 6 have it with patch 0007 of forge/portage/patches/x11-drivers/xf86-video-nouveau."""
import ctypes as c, os, subprocess, sys, tempfile, time
RGB = [(255, 255, 255), (0, 0, 0), (128, 128, 128), (64, 64, 64), (192, 192, 192), (200, 50, 50), (50, 160, 80), (50, 80, 200), (200, 180, 50), (60, 180, 190), (180, 60, 170), (235, 180, 150), (180, 120, 90), (90, 60, 45), (120, 160, 220), (30, 60, 110),
       (70, 110, 40), (150, 190, 100), (240, 130, 30), (120, 20, 30), (20, 90, 90), (90, 30, 110), (220, 220, 160), (160, 220, 220), (220, 160, 220), (100, 100, 160), (160, 100, 100), (100, 160, 100), (210, 90, 120), (40, 40, 80), (80, 40, 40), (40, 80, 40)]
W, H, NEAR = 640, 360, 5; KINDS = dict([("bt.601", (.299, .114)), ("bt.709", (.2126, .0722))]); bad = 0


class Image(c.Structure): _fields_ = [("width", c.c_int), ("height", c.c_int), ("offset", c.c_int), ("format", c.c_int), ("data", c.c_void_p), ("order", c.c_int), ("unit", c.c_int), ("bits", c.c_int), ("pad", c.c_int), ("depth", c.c_int), ("line", c.c_int)]
class Adaptor(c.Structure): _fields_ = [("base", c.c_ulong), ("ports", c.c_ulong), ("type", c.c_char), ("name", c.c_char_p), ("nf", c.c_ulong), ("f", c.c_void_p), ("na", c.c_ulong)]


x = c.CDLL("libX11.so.6"); x.XOpenDisplay.restype = c.c_void_p; x.XDefaultRootWindow.restype = c.c_ulong; x.XGetImage.restype = c.POINTER(Image); x.XGetImage.argtypes = [c.c_void_p, c.c_ulong, c.c_int, c.c_int, c.c_uint, c.c_uint, c.c_ulong, c.c_int]
d = c.c_void_p(x.XOpenDisplay(None)); d.value or sys.exit("there's no screen"); root = x.XDefaultRootWindow(d); w, h = x.XDisplayWidth(d, 0), x.XDisplayHeight(d, 0)


def film(path, kr, kb):   # 8 x 4 colours, as I420 with 16-235 and 16-240
    y = u = v = b""
    for row in range(4):
        three = [[], [], []]
        for r, g, b in RGB[row * 8:row * 8 + 8]: l = kr * r + (1 - kr - kb) * g + kb * b; three[0].append(16 + l * 219 / 255); three[1].append(128 + (b - l) / (2 * (1 - kb)) * 224 / 255); three[2].append(128 + (r - l) / (2 * (1 - kr)) * 224 / 255)
        line = [b"".join(bytes([round(i)]) * n for i in p) for p, n in zip(three, (W // 8, W // 16, W // 16))]; y += line[0] * (H // 4); u += line[1] * (H // 8); v += line[2] * (H // 8)
    open(path, "wb").write((y + u + v) * 100)


def yuv(kind, wide, high, pitches):   # the same as three planes, for an image of X's
    planes = [b"", b"", b""]; raw = open(f"{T}/{kind}", "rb").read(W * H * 3 // 2); at = 0
    for k, (pw, ph) in enumerate(((W, H), (W // 2, H // 2), (W // 2, H // 2))): planes[k] = b"".join(raw[at + r * pw:at + r * pw + pw].ljust(pitches[k], b"\0") for r in range(ph)); at += pw * ph
    return planes


def play(kind, *more): return subprocess.Popen(["mpv", "--no-config", "--no-osc", "--no-audio", *more, "--demuxer=rawvideo", f"--demuxer-rawvideo-w={W}", f"--demuxer-rawvideo-h={H}", "--demuxer-rawvideo-mp-format=yuv420p", "--demuxer-rawvideo-fps=5", "--vf=format=colormatrix=" + kind, f"{T}/{kind}"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)


def look(what, kind, left, top, wide, high, rows=range(4)):
    global bad
    q = x.XGetImage(d, root, 0, 0, w, h, c.c_ulong(0xffffffff), 2); i = q.contents; data = c.string_at(i.data, i.line * h); x.XDestroyImage(q); off = []
    for k, want in enumerate(RGB):
        if k // 8 not in rows: continue
        cx, cy = int(left + (k % 8 + .5) * wide / 8), int(top + (k // 8 + .5) * high / 4); b = data[cy * i.line + 4 * cx:cy * i.line + 4 * cx + 4]; got = tuple(b[1:4] if i.order else b[2::-1]); off.append((max(abs(m - n) for m, n in zip(want, got)), want, got))
    good = max(off)[0] <= NEAR; bad += not good
    print(("   ok: " if good else "   BAD: ") + f"{what}, {kind}: at most {max(off)[0]} of 255 off, {sum(o[0] for o in off) / len(off):.1f} on average, {sum(o[0] > NEAR for o in off)} of {len(off)} by more than {NEAR}; the worst " + ", ".join(f"{a} shown as {b}" for _, a, b in sorted(off, reverse=True)[:2]), flush=True)


class XvImage(c.Structure): _fields_ = [("id", c.c_int), ("width", c.c_int), ("height", c.c_int), ("size", c.c_int), ("planes", c.c_int), ("pitches", c.POINTER(c.c_int)), ("offsets", c.POINTER(c.c_int)), ("data", c.c_void_p), ("obdata", c.c_void_p)]
class Setting(c.Structure): _fields_ = [("a", c.c_ulong * 4), ("b", c.c_int * 3), ("e", c.c_ulong * 2), ("under", c.c_int), ("f", c.c_long * 2), ("redirect", c.c_int), ("g", c.c_ulong * 2)]


ASK = os.environ.get("ASK", "XV_ITURBT_709").encode()   # XV_COLORSPACE with X's own adaptor (glamor), which has the same two values


class Program:   # one of its own for X, with a window, a port and a film
    def __init__(self, adaptor, kind, place, ask=True):
        self.kind, self.d = kind, c.c_void_p(x.XOpenDisplay(None)); self.w = self.window(place); self.gc = c.c_void_p(x.XCreateGC(self.d, self.w, c.c_ulong(0), None))
        self.port = next(p for p in range(adaptor.base, adaptor.base + adaptor.ports) if v.XvGrabPort(self.d, c.c_ulong(p), c.c_ulong(0)) == 0)
        if ask: v.XvSetPortAttribute(self.d, c.c_ulong(self.port), c.c_ulong(x.XInternAtom(self.d, ASK, 0)), int(kind == "bt.709"))
        self.image = v.XvCreateImage(self.d, c.c_ulong(self.port), 0x32315659, None, W, H); m = self.image.contents; self.memory = c.create_string_buffer(m.size); m.data = c.addressof(self.memory); y, a, b = yuv(kind, W, H, [m.pitches[k] for k in range(3)])
        for k, plane in enumerate((y, b, a)): c.memmove(m.data + m.offsets[k], plane, len(plane))   # YV12: V before U
    def window(self, place):
        win = c.c_ulong(x.XCreateSimpleWindow(self.d, c.c_ulong(x.XDefaultRootWindow(self.d)), *place, 0, c.c_ulong(0), c.c_ulong(0x808080))); a = Setting(redirect=1); x.XChangeWindowAttributes(self.d, win, c.c_ulong(1 << 9), c.byref(a)); x.XMapRaised(self.d, win); self.place = place; x.XSync(self.d, 0); return win
    def show(self): v.XvPutImage(self.d, c.c_ulong(self.port), self.w, self.gc, self.image, 0, 0, W, H, 0, 0, *self.place[2:]); x.XSync(self.d, 0)
    def size(self, *place): self.place = place; x.XMoveResizeWindow(self.d, self.w, *place); x.XSync(self.d, 0)
    def gone(self): x.XCloseDisplay(self.d)


x.XCreateGC.restype = x.XCreateSimpleWindow.restype = x.XInternAtom.restype = c.c_ulong


def round_of(films):
    for _ in range(8): [f.show() for f in films]; time.sleep(.05)
    time.sleep(.4)


def two(name, adaptor):
    big = (40, 60, w // 2 - 60, h // 2 - 60); other = (w // 2 + 20, h // 2 + 20, w // 2 - 60, h // 2 - 60); one, last = Program(adaptor, "bt.709", big), Program(adaptor, "bt.601", other)
    round_of([one, last]); [look(f"{name}, two programs at a time", f.kind, *f.place) for f in (one, last)]
    one.size(40, 60, 240, 136); round_of([last, one]); [look(f"{name}, the first one made smaller", f.kind, *f.place) for f in (one, last)]
    one.size(20, 40, w - 60, h // 2 - 30); round_of([one, last]); [look(f"{name}, the first one made larger", f.kind, *f.place) for f in (one, last)]
    lid = one.window((20, 40, w - 60, h // 4 - 15)); one.place = (20, 40, w - 60, h // 2 - 30); round_of([one, last]); look(f"{name}, its upper half covered", one.kind, *one.place, rows=(2, 3)); look(f"{name}, the other meanwhile", last.kind, *last.place)
    x.XUnmapWindow(one.d, lid); round_of([one, last]); [look(f"{name}, bare again", f.kind, *f.place) for f in (one, last)]
    port = one.port; one.gone(); time.sleep(.3); third = Program(adaptor, "bt.601", big, ask=False); round_of([third, last]); look(f"{name}, port {third.port - adaptor.base} after one who wanted BT.709 {'there' if third.port == port else 'ELSEWHERE'} has gone, asking for nothing", third.kind, *third.place); third.gone(); last.gone()
    # the port only given back, its user still there
    one = Program(adaptor, "bt.709", big); round_of([one]); port = one.port; v.XvUngrabPort(one.d, c.c_ulong(port), c.c_ulong(0)); x.XUnmapWindow(one.d, one.w); x.XSync(one.d, 0); third = Program(adaptor, "bt.601", big, ask=False); round_of([third]); look(f"{name}, port {third.port - adaptor.base} given back by one who wanted BT.709 {'there' if third.port == port else 'ELSEWHERE'}, asking for nothing", third.kind, *third.place); third.gone(); one.gone()


ways = [("x11", ["--vo=x11"], None)]
if os.environ.get("VO", "xv") == "xv":
    v = c.CDLL("libXv.so.1"); v.XvCreateImage.restype = c.POINTER(XvImage); n, a = c.c_uint(0), c.POINTER(Adaptor)(); v.XvQueryAdaptors(d, c.c_ulong(root), c.byref(n), c.byref(a)); ways = [(a[k].name.decode(), ["--vo=xv", f"--xv-adaptor={k}"], a[k]) for k in range(n.value) if b"texture" in a[k].name.lower() or b"quality" in a[k].name.lower()]
    print("adaptors here:", ", ".join(a[k].name.decode() for k in range(n.value))); ways or sys.exit("no texture adaptor here")
with tempfile.TemporaryDirectory(dir="/var/tmp") as T:
    for kind in KINDS: film(f"{T}/{kind}", *KINDS[kind])
    s = min(w / W, h / H); wide, high = W * s, H * s
    for name, how, adaptor in ways:
        for kind in KINDS:
            p = play(kind, *how, "--fs"); time.sleep(6)
            if p.poll() is None: look(f"{name}, mpv", kind, (w - wide) / 2, (h - high) / 2, wide, high); p.terminate(); p.communicate()
            else: bad += 1; print(f"   BAD: {name}, mpv is gone:", p.communicate()[0][-300:])
        if adaptor: two(name, adaptor)
print("ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad))
