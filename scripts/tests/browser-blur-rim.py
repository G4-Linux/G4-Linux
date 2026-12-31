#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""When something inside a blurred element changes, all of the blur is painted again, its rim too, and nothing else is painted more than before (our engine's patch 0297).

  browser-blur-rim.py                 with a Browser built here from browser/g4-browser.c, on this computer's own WebKitGTK; needs Xvfb and a compiler
  BROWSER=PATH browser-blur-rim.py    with that one, on the X server and the message bus there are (for a G4's own Browser and engine)
  LONG=3                              for a slow computer: all waits this many times as long
  ONLY=word                           only the rounds with this word in their name; ONLY=areas: only the painted areas
  AREAS=FILE                          write the painted areas of ordinary pages there; if the file is there already, they have to be the same as in it (for another engine)

In each round something in a filtered element changes, or the element itself, and then the screen has to be the same as in a page that had it so from the start and has been painted in full. The painted area is
what the X server says was drawn on where the page is; a blurred box somewhere else on the page mustn't change it. Another WebKit that draws with Skia may be out by a few steps of colour: that's allowed without BROWSER."""
import ctypes, http.server, json, os, shutil, struct, subprocess, sys, tempfile, threading, time, zlib
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); GIVEN = B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1)); ONLY = os.environ.get("ONLY", ""); AREAS = os.environ.get("AREAS")
if not B and not os.environ.get("RIM_TEST"):
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, RIM_TEST="1")).returncode)
T = tempfile.mkdtemp(prefix="rim-", dir=os.environ.get("TMPDIR", "/var/tmp")); H = T + "/home"; os.makedirs(H); bad = looked = 0; state = {}; orders = []; WIDE, HIGH = 620, 400

BOX = "<div id=glow><div id=a></div></div>"
# (what, the page, its style, what happens, how a page has it so from the start if that's something else)
ROUNDS = [
    ("a picture comes late", "<div id=glow><img id=i src=/a.png?late></div>", "", "", "i.src = '/a.png'"),
    ("a colour changes", BOX, "", "a.style.background = '#fd0'", None),
    ("a child moves under a shadow", BOX, "#glow { filter: drop-shadow(14px 9px 8px #000); background: none }", "a.style.left = '90px'", None),
    ("text changes", "<div id=glow><b id=b>Mountains</b></div>", "", "b.firstChild.data = 'Lakes and'", None),
    ("text is selected", "<div id=glow><b id=b>Mountains</b></div>", "", "getSelection().selectAllChildren(b)", None),
    ("the pointer is over it", "<div id=glow><div id=a class=hot></div></div>", ".hot:hover, .hot.on { background: #fd0 !important }", "POINTER", "a.className = 'hot on'"),
    ("a child moves", BOX, "", "a.style.left = '170px'", None),
    ("a child is taken away", BOX, "", "a.remove()", None),
    ("a child is added", BOX, "", "n = document.createElement('div'); n.style.cssText = 'position: absolute; right: 0; bottom: 0; width: 60px; height: 50px; background: #fff'; glow.append(n)", None),
    ("a canvas is drawn on", "<div id=glow><canvas id=c width=200 height=140></canvas></div>", "", "p = c.getContext('2d'); p.fillStyle = '#fff'; p.fillRect(0, 0, 50, 140)", None),
    ("a blur in a shadow", "<div id=glow><div id=in><div id=a></div></div></div>", "#glow { filter: drop-shadow(0 20px 6px #000); background: none } #in { position: absolute; inset: 20px; filter: blur(9px); background: none }", "a.style.left = '90px'", None),
    ("a colour filter in a blur", "<div id=glow><div id=in><div id=a></div></div></div>", "#in { position: absolute; inset: 20px; filter: brightness(.6); background: #28c }", "a.style.background = '#fd0'", None),
    ("a blur in a colour filter", "<div id=out><div id=glow><div id=a></div></div></div>", "#out { position: absolute; inset: 0; filter: brightness(.6) }", "a.style.background = '#fd0'", None),
    ("the blur is cut by a box around it", "<div id=out><div id=glow><div id=a></div></div></div>", "#out { position: absolute; left: 100px; top: 70px; width: 200px; height: 130px; overflow: hidden } #glow { left: 10px; top: 10px }", "a.style.background = '#fd0'", None),
    ("a list in it is scrolled", "<div id=glow><div id=l><i></i><i></i><i></i><i></i></div></div>", "#l { position: absolute; inset: 0; overflow: hidden }", "l.scrollTop = 90", None),
    ("a list around it is scrolled", "<div id=out><div id=glow><div id=a></div></div><div style='height: 900px'></div></div>", "#out { position: absolute; left: 40px; top: 20px; width: 420px; height: 300px; overflow: hidden }", "out.scrollTop = 60", None),
    ("a fixed box in it", "<div id=glow><div id=a style='position: fixed'></div></div>", "", "a.style.background = '#fd0'", None),
    ("it's fixed, and the page is scrolled", BOX, "#glow { position: fixed }", "scrollTo(0, 50); a.style.background = '#fd0'", None),
    ("a page that's scrolled", BOX, "", "scrollTo(0, 50); a.style.background = '#fd0'", None),
    ("a zoom of 1.5", BOX, "#glow { zoom: 1.5 }", "a.style.background = '#fd0'", None),
    ("it's turned and made larger", BOX, "#glow { transform: scale(1.4, 1.1) rotate(8deg) }", "a.style.background = '#fd0'", None),
    ("a word in a line", "<p id=out>Some <span id=glow>words</span> in a line</p>", "#out { position: absolute; left: 90px; top: 60px; font: 50px serif } #glow { position: static; background: none; filter: blur(8px) }", "glow.style.color = '#fff'", None),
    ("a frame in it", "<div id=glow><iframe id=f src=/frame></iframe></div>", "#f { position: absolute; left: 0; top: 0; width: 200px; height: 140px; border: 0 }", "f.contentDocument.body.style.background = '#fd0'", "f.onload = () => { f.contentDocument.body.style.background = '#fd0'; }"),
    ("a drawing in it", "<div id=glow><svg width=200 height=140><rect id=r width=200 height=70 fill='#c42'></rect></svg></div>", "", "r.setAttribute('fill', '#fd0')", None),
    ("a filter of its own", "<svg width=0 height=0><filter id=own><feGaussianBlur stdDeviation=12 /></filter></svg>" + BOX, "#glow { filter: url(#own) }", "a.style.background = '#fd0'", None),
    ("in columns", "<div id=out><div style='height: 330px'></div><div id=glow><div id=a></div></div><div style='height: 100px'></div></div>", "#out { position: absolute; left: 30px; top: 20px; width: 540px; height: 340px; columns: 2 } #glow { position: relative; left: 40px; top: 20px; break-inside: avoid }", "a.style.background = '#fd0'", None),
    ("the element moves", BOX, "#glow { filter: drop-shadow(0 0 12px #000) }", "glow.style.left = '260px'", None),
    ("it's made smaller", BOX, "#glow { filter: drop-shadow(0 0 12px #000) }", "glow.style.width = '90px'; glow.style.height = '60px'", None),
    ("it moves with what's in it", BOX, "", "glow.style.left = '260px'; a.style.background = '#fd0'", None),
    ("it's hidden", BOX, "", "glow.style.visibility = 'hidden'", None),
    ("it's taken away", BOX, "", "glow.remove()", None),
    ("the blur is taken away", BOX, "", "glow.style.filter = 'none'", None),
    ("then a colour changes", BOX, "", "glow.style.filter = 'none'; await picture(); a.style.background = '#fd0'", "glow.style.filter = 'none'; a.style.background = '#fd0'"),
    ("a colour filter comes for the blur", BOX, "", "glow.style.filter = 'brightness(.5)'; await picture(); a.style.left = '170px'", "glow.style.filter = 'brightness(.5)'; a.style.left = '170px'"),
    ("a colour filter comes for the blur, and nothing else", BOX, "", "glow.style.filter = 'brightness(.5)'", None),
    ("a blur of nothing comes for the blur", BOX, "", "glow.style.filter = 'blur(0)'", None),
    ("a smaller blur comes, and it moves", BOX, "", "glow.style.filter = 'blur(3px)'; glow.style.left = '170px'", None),
    ("a blur comes, then a colour", BOX, "#glow { filter: none }", "glow.style.filter = 'blur(10px)'; await picture(); a.style.background = '#fd0'", "glow.style.filter = 'blur(10px)'; a.style.background = '#fd0'"),
]
PLAIN = "<div id=t>Some text in a line</div><div id=m></div><div id=l><i></i><i></i><i></i><i></i></div><img id=i width=90 height=60 src=/a.png><canvas id=c width=90 height=60></canvas><div id=o><div id=n></div></div><svg width=90 height=60><rect id=r width=90 height=60 fill='#c42'></rect></svg>"
PLAINSTYLE = "#t { font: 20px serif; width: 240px } #m { position: absolute; left: 300px; top: 20px; width: 60px; height: 40px; background: #28c } #l { width: 90px; height: 60px; overflow: hidden; display: inline-block } #o { width: 200px; height: 40px; outline: 3px solid #fff; margin: 8px } #n { width: 40px; height: 20px; background: #28c }"
CHANGES = [("text", "t.firstChild.data = 'Other text in a line'"), ("a colour", "n.style.background = '#fd0'"), ("a box that moves", "m.style.left = '380px'"), ("a list", "l.scrollTop = 30"), ("a picture", "i.src = '/b.png'"), ("a canvas", "p = c.getContext('2d'); p.fillStyle = '#fff'; p.fillRect(10, 10, 30, 20)"),
           ("an outline", "o.style.outlineColor = '#fd0'"), ("a selection", "getSelection().selectAllChildren(t)"), ("a drawing", "r.setAttribute('fill', '#fd0')"), ("a layout", "t.style.width = '200px'; t.style.paddingBottom = '12px'"), ("a shadow", "m.style.boxShadow = '0 0 12px #000'"), ("hidden", "m.style.visibility = 'hidden'")]
FAR = "<div style='position: absolute; left: 430px; top: 230px; width: 90px; height: 70px; background: #a3c; filter: blur(9px)'></div>"
PAGE = """<!DOCTYPE html><html><head><title>rim</title><style>body { margin: 0; height: 3000px; background: #456 } #glow { position: absolute; left: 130px; top: 90px; width: 200px; height: 140px; background: #28c; filter: blur(12px) } #glow b { font: 44px/140px serif; color: #fff }
#a { position: absolute; left: 0; top: 0; width: 80px; height: 140px; background: #c42 } img, canvas { display: inline-block } #glow img, #glow canvas { display: block; width: 200px; height: 140px } i { display: block; height: 45px; background: #fff } i:nth-child(2n) { background: #000 }
%s #all { position: fixed; inset: 0; border: 1px solid transparent; pointer-events: none }</style></head><body>%s<div id="all"></div><script>
let turn = 0, at = null; const picture = () => new Promise((done) => requestAnimationFrame(() => setTimeout(done, 60)));
const change = async () => { with (window) { %s } }, orders = { change, all: async () => { for (const v of ["hidden", ""]) { all.style.visibility = v; await picture(); } }, go: (to) => { location = to; return new Promise(() => { }); } };
addEventListener("mousedown", (e) => { at = [e.clientX, e.clientY]; });
const talk = async () => { for (;;) { const what = await (await fetch("/talk", { method: "POST", body: JSON.stringify({ page: "%s", turn, at, size: [innerWidth, innerHeight] }) })).json(); if (what[0]) { await orders[what[0]](...what.slice(1)); turn++; } else await new Promise((done) => setTimeout(done, 40)); } };
%s addEventListener("load", () => talk());
</script></body></html>"""


def png(width, height, pixel):
    def chunk(name, data): return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(b"".join(b"\0" + b"".join(bytes(pixel(a, b)) for a in range(width)) for b in range(height)))) + chunk(b"IEND", b"")


PICTURES = {"a.png": png(200, 140, lambda a, b: (250, a, 40)), "b.png": png(90, 60, lambda a, b: (20, 2 * a, 4 * b))}


class Pages(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(s, *a): pass

    def send(s, kind, data):
        s.send_response(200); s.send_header("Content-Type", kind); s.send_header("Content-Length", str(len(data))); s.send_header("Cache-Control", "no-store"); s.end_headers(); s.wfile.write(data)

    def do_GET(s):
        name, _, late = s.path[1:].partition("?")
        if name in PICTURES:
            if late: time.sleep(.5 * LONG)
            s.send("image/png", PICTURES[name])
        elif name == "frame": s.send("text/html", b"<body style='margin: 0; background: #c42'>")
        elif name[:1] in "rp":   # r3-0: round 3 as it begins, r3-1: as it ends; p2-0: ordinary page for change 2, p2-1: with a blur elsewhere
            k, end = map(int, name[1:].split("-"))
            if name[0] == "r": _, body, style, how, start = ROUNDS[k]; first = f"orders.change(); " if end else ""; how = start or how if end else "" if how == "POINTER" else how
            else: body, style, how, first = PLAIN + FAR * end, PLAINSTYLE, CHANGES[k][1], ""
            s.send("text/html; charset=utf-8", (PAGE % (style, body, how, name, first)).encode())
        else: s.send_error(404)

    def do_POST(s):
        global state
        state = json.loads(s.rfile.read(int(s.headers["Content-Length"]))); s.send("application/json", json.dumps(orders.pop(0) if orders else [""]).encode())


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1


def until(what, seconds=60):
    end = time.time() + seconds * LONG
    while time.time() < end:
        if p.poll() is not None: break
        if what(): return True
        time.sleep(.02)
    ok(False, "the Browser is still there" if p.poll() is not None else "the page answers"); raise SystemExit(1)


def tell(*order): n = state["turn"]; orders.append(order); until(lambda: state["turn"] > n)
def wait(seconds): time.sleep(seconds * LONG)
def go(page): orders.append(["go", "/" + page]); until(lambda: state["page"] == page); wait(.8)
def pointer(a, b): t.XTestFakeMotionEvent(d, -1, a, b, now); x.XSync(d, 0)


class Image(ctypes.Structure): _fields_ = [("width", ctypes.c_int), ("height", ctypes.c_int), ("offset", ctypes.c_int), ("format", ctypes.c_int), ("data", ctypes.c_void_p), ("order", ctypes.c_int), ("unit", ctypes.c_int), ("bits", ctypes.c_int), ("pad", ctypes.c_int), ("depth", ctypes.c_int), ("line", ctypes.c_int), ("pixel", ctypes.c_int)]
class Damage(ctypes.Structure): _fields_ = [("type", ctypes.c_int), ("serial", ctypes.c_ulong), ("sent", ctypes.c_int), ("display", ctypes.c_void_p), ("drawable", ctypes.c_ulong), ("damage", ctypes.c_ulong), ("level", ctypes.c_int), ("more", ctypes.c_int), ("time", ctypes.c_ulong), ("a", ctypes.c_short), ("b", ctypes.c_short), ("w", ctypes.c_ushort), ("h", ctypes.c_ushort), ("rest", ctypes.c_long * 24)]


def look():   # what's on the screen where the page is, without its first line, where the Browser's edge changes while something loads
    i = x.XGetImage(d, x.XDefaultRootWindow(d), left, top + 1, min(WIDE, state["size"][0]), min(HIGH, state["size"][1] - 1), ctypes.c_ulong(0xffffffff), 2).contents; data = ctypes.string_at(i.data, i.line * i.height); return i.line, data


def differ(a, b):   # how many pixels, where, and by how much
    line = a[0]; at = [n // 4 for n in range(0, len(a[1]), 4) if a[1][n:n + 4] != b[1][n:n + 4]]; most = max(abs(m - n) for m, n in zip(a[1], b[1])) if at else 0
    if not at or most < 2 or most < 8 and not GIVEN: return ""
    rows, columns = [n // (line // 4) for n in at], [n % (line // 4) for n in at]; return f"{len(at)} pixels differ, at {min(columns)}-{max(columns)},{min(rows)}-{max(rows)}, by {most} at most"


def painted():   # the rectangles that were drawn on since it was asked last, without the scroll bar, which goes away by itself after a while
    x.XSync(d, 0); e = Damage(); seen = []
    while x.XPending(d):
        x.XNextEvent(d, ctypes.byref(e))
        if e.type != damage: continue
        a, b, c, f = max(e.a, left), max(e.b, top), min(e.a + e.w, left + WIDE), min(e.b + e.h, top + HIGH)
        if a < c and b < f: seen.append((a - left, b - top, c - a, f - b))
    return seen


if not B and subprocess.run(["pkg-config", "--exists", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0"]).returncode: print("needs WebKitGTK's headers"); sys.exit(2)
try:
    if not B:
        B = T + "/g4-browser"; flags = subprocess.run(["pkg-config", "--cflags", "--libs", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0", "x11"], capture_output=True, text=True, check=True).stdout.split()
        subprocess.run(["gcc", "-O1", "-w", f"-I{ROOT}/browser", "-o", B, f"{ROOT}/browser/g4-browser.c", f"{ROOT}/browser/reader.c", *flags, "-lm"], check=True)
    x, t, g = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6"), ctypes.CDLL("libXdamage.so.1"); x.XOpenDisplay.restype = ctypes.c_void_p; x.XDefaultRootWindow.restype = ctypes.c_ulong; x.XGetImage.restype = ctypes.POINTER(Image); d = ctypes.c_void_p(x.XOpenDisplay(None)); now = ctypes.c_ulong(0)
    x.XGetImage.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_int, ctypes.c_uint, ctypes.c_uint, ctypes.c_ulong, ctypes.c_int]; g.XDamageCreate.restype = ctypes.c_ulong; g.XDamageCreate.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int]
    first, error = ctypes.c_int(), ctypes.c_int(); g.XDamageQueryExtension(d, ctypes.byref(first), ctypes.byref(error)); damage = first.value
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); server.daemon_threads = True; server.handle_error = lambda *a: None; threading.Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ, HOME=H, XDG_CONFIG_HOME=H + "/.config", XDG_CACHE_HOME=H + "/.cache", XDG_DATA_HOME=H + "/.local/share")
    p = subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/r1-0"], env=env, stdout=subprocess.DEVNULL, stderr=open(os.environ.get("ERR", "/dev/null"), "w"))
    until(lambda: state, 120); wait(1.5); w, h = x.XDisplayWidth(d, 0), x.XDisplayHeight(d, 0); pointer(w // 2, h // 2); t.XTestFakeButtonEvent(d, 1, 1, now); t.XTestFakeButtonEvent(d, 1, 0, now); x.XSync(d, 0); until(lambda: state["at"]); left, top = w // 2 - state["at"][0], h // 2 - state["at"][1]
    pointer(w - 2, h - 2)

    for k, (what, body, style, how, start) in enumerate(ROUNDS):
        if ONLY not in what: continue
        go(f"r{k}-0"); before = look()
        if how == "POINTER": pointer(left + 160, top + 150); wait(1)
        elif how: tell("change"); wait(1)
        else: wait(1)
        seen = look(); pointer(w - 2, h - 2); go(f"r{k}-1"); tell("all"); wait(1); fresh = look(); wrong = differ(seen, fresh); ok(not wrong, what + (": " + wrong if wrong else ""))
        if how and not differ(before, fresh): ok(False, "   (nothing of it can be seen: the test is wrong)")

    if ONLY in ("", "areas"):
        g.XDamageCreate(d, x.XDefaultRootWindow(d), 0); areas = {}
        for k, (what, _) in enumerate(CHANGES):
            for end in 0, 1: go(f"p{k}-{end}"); wait(.4); painted(); tell("change"); wait(1); areas[what, end] = sum(c * f for _, _, c, f in painted())
            ok(0 < areas[what, 0] == areas[what, 1], f"{what}: {areas[what, 0]} pixels painted" + ("" if areas[what, 0] == areas[what, 1] else f", and {areas[what, 1]} with a blur elsewhere on the page"))
        mine = {what: areas[what, 0] for what, _ in CHANGES}
        if AREAS and os.path.exists(AREAS): other = json.load(open(AREAS)); ok(mine == other, "as much as with the other engine" + "".join(f"; {what}: {mine[what]}, not {other.get(what)}" for what in mine if mine[what] != other.get(what)))
        elif AREAS: json.dump(mine, open(AREAS, "w"))
    p.terminate()
finally:
    try: p.kill()
    except NameError: pass
    shutil.rmtree(T, ignore_errors=True)
print("NOTHING TESTED: no case has that name" if not looked else "ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad) if looked else 2)
