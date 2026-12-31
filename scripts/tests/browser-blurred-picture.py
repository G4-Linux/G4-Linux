#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What's under a blur is shown as it is, however often the page in front of it is painted, and it costs little as long as it stays the same (our engine's patches 0294 and 0295).

  browser-blurred-picture.py               with a Browser built here from browser/g4-browser.c, on this computer's own WebKitGTK; needs Xvfb and a compiler
  BROWSER=PATH browser-blurred-picture.py  with that one, on the X server and the message bus there are (for a G4's own Browser and engine)
  LONG=3                                   for a slow computer: all waits this many times as long
  ONLY=word                                only the rounds with this word in their name; ONLY=times: only the times

A blurred picture lies behind a frame that's painted all the time, as a video would be. In each round something about the picture changes, and then the screen has to be the same to the last pixel as in a page that had
it so from the start. The engine keeps a blur's result while nothing in it changes: a round fails if it goes on showing the old one. The times at the end fail on a G4 without the patches; a computer that has such
a blur done within one picture of the screen passes them anyway. Another WebKit that draws with Skia may be out by a few steps of colour at a tile's edge: that's allowed without BROWSER."""
import ctypes, http.server, json, os, shutil, signal, struct, subprocess, sys, tempfile, threading, time, zlib
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); GIVEN = B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1)); ONLY = os.environ.get("ONLY", "")
if not B and not os.environ.get("BLUR_TEST"):
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, BLUR_TEST="1")).returncode)
T = tempfile.mkdtemp(prefix="blurred-", dir=os.environ.get("TMPDIR", "/var/tmp")); H = T + "/home"; os.makedirs(H); bad = looked = 0; state = {}; orders = []
WIDE, HIGH = 760, 420

# (what happens, and how)
STEPS = [
    ("nothing changes", ""),
    ("the next picture comes, some time after its name", "img.src = '/b.png?late'"),
    ("the picture is made smaller", "img.style.width = '60%'"),
    ("a box around it gets a colour", "box.style.backgroundColor = '#a33'"),
    ("a box around it gets a picture", "box.style.backgroundImage = 'url(/a.png?late)'"),
    ("a box around it moves", "box.style.marginLeft = '40px'"),
    ("the picture gets half transparent", "img.style.opacity = .5"),
    ("a class changes how it's cut", "glow.className = 'cut'"),
    ("a colour goes over into another one", "box.style.transition = 'background-color .4s'; box.offsetWidth; box.style.backgroundColor = '#3a7'"),
    ("a picture that moves", "img.style.opacity = 1; img.src = '/moves.png'"),
    ("a still picture again", "img.src = '/a.png'"),
    ("an empty box is added", "extra = document.createElement('div'); extra.style.cssText = 'position: absolute; left: 90px; top: 60px; width: 120px; height: 90px; background: #fd0'; link.append(extra)"),
    ("and moved", "extra.style.transform = 'translate(200px, 30px)'"),
    ("and taken away", "extra.remove()"),
    ("the picture is hidden", "img.style.visibility = 'hidden'"),
    ("and shown", "img.style.visibility = ''"),
    ("text is added", "words = document.createElement('b'); words.textContent = 'Mountains'; link.append(words)"),
    ("the text changes", "words.firstChild.data = 'Lakes'"),
    ("the text is selected", "getSelection().selectAllChildren(words)"),
    ("and no longer", "getSelection().removeAllRanges()"),
    ("a canvas is added", "canvas = document.createElement('canvas'); canvas.width = canvas.height = 150; words.replaceWith(canvas); pen = canvas.getContext('2d'); pen.fillStyle = '#fff'; pen.fillRect(10, 10, 90, 90)"),
    ("the canvas is drawn on", "pen.fillStyle = '#06f'; pen.fillRect(40, 40, 100, 60)"),
    ("a list is added", "list = document.createElement('div'); list.style.cssText = 'position: absolute; left: 20px; top: 20px; width: 200px; height: 80px; overflow: hidden'; list.innerHTML = '<i></i><i></i><i></i><i></i>'; canvas.replaceWith(list)"),
    ("the list is scrolled", "list.scrollTop = 60"),
    ("the list goes, and the whole layer moves", "list.remove(); glow.style.left = '70px'"),
    ("the radius is another one", "glow.style.filter = 'blur(7px)'"),
    ("a shadow in place of the blur", "glow.style.filter = 'drop-shadow(9px 12px 6px #000)'"),
    ("both and a colour", "glow.style.filter = 'blur(20px) drop-shadow(0 0 9px #0ff) saturate(2)'"),
    ("the page is scrolled", "scrollTo(0, 35)"),
]
PAGE = """<!DOCTYPE html><html><head><title>blurred</title><style>body { margin: 0; height: 3000px; background: #456 } #glow { position: absolute; left: 50px; top: 45px; width: %dpx; height: %dpx; filter: blur(15px) }
#glow.cut { border-radius: 60px; overflow: hidden } #link, #box { display: block; height: 100%% } #img { width: 100%%; height: 100%%; display: block; object-fit: cover } b { position: absolute; left: 60px; top: 50px; font: 60px serif; color: #fff }
canvas { position: absolute; left: 80px; top: 90px } i { display: block; height: 30px; background: #fff } i:nth-child(2n) { background: #000 }
#front { position: absolute; left: 0; top: 0; width: %dpx; height: %dpx; box-sizing: border-box; border: 3px solid #000 }</style></head><body>
<div id="glow"><a id="link"><span id="box"><img id="img" src="/a.png"></span></a></div><div id="front"></div><script>
const [glow, link, box, img, front] = ["glow", "link", "box", "img", "front"].map((id) => document.getElementById(id)), steps = %s; let extra, words, canvas, pen, list, turn = 0, running = false, each = "", pictures = 0, first = 0, last = 0, at = null;
const step = (k) => (0, eval)("(({ glow, link, box, img }) => { with (window.own) { " + steps[k] + " } })")(window.parts); window.parts = { glow, link, box, img }; window.own = { extra, words, canvas, pen, list };
const picture = (now) => { if (!running) return; pictures++; first = first || now; last = now; front.style.borderColor = pictures & 1 ? "#111" : "#222"; if (each) box.style.backgroundColor = pictures & 1 ? "#123456" : "#123457"; requestAnimationFrame(picture); };
const orders = { step, run: (e) => { each = e; pictures = first = last = 0; running = true; requestAnimationFrame(picture); }, filter: (f) => { glow.style.filter = f; },
  stop: () => new Promise((done) => { running = false; front.style.borderColor = "#000"; requestAnimationFrame(() => requestAnimationFrame(() => setTimeout(done, 100))); }), go: (to) => { location = to; return new Promise(() => { }); } };
addEventListener("mousedown", (e) => { at = [e.clientX, e.clientY]; });
for (let k = 0; k < %d; k++) step(k);
const talk = async (said) => { for (;;) { const [what, ...with_] = await (await fetch("/talk", { method: "POST", body: JSON.stringify({ page: "%s", turn, at, size: [innerWidth, innerHeight], ms: pictures > 1 ? (last - first) / (pictures - 1) : 0 }) })).json();
  if (what) { await orders[what](...with_); turn++; } else await new Promise((done) => setTimeout(done, 40)); } };
addEventListener("load", () => talk());
</script></body></html>"""


def png(width, height, pixel, frames=1):   # a picture, or one with two frames that stops at the second
    def chunk(name, data): return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))
    out = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)); number = 0
    if frames > 1: out += chunk(b"acTL", struct.pack(">II", frames, 1))
    for f in range(frames):
        data = zlib.compress(b"".join(b"\0" + b"".join(bytes(pixel(a, b, f)) for a in range(width)) for b in range(height)))
        if frames > 1: out += chunk(b"fcTL", struct.pack(">IIIIIHHBB", number, width, height, 0, 0, 400, 1000, 0, 0)); number += 1
        if f: out += chunk(b"fdAT", struct.pack(">I", number) + data); number += 1
        else: out += chunk(b"IDAT", data)
    return out + chunk(b"IEND", b"")


PICTURES = {
    "a.png": png(190, 105, lambda a, b, f: (a, 2 * b, 255 * ((a // 24 + b // 21) % 2))),
    "b.png": png(190, 105, lambda a, b, f: (255 * ((a // 38) % 2), 255 - a, 255 - 2 * b)),
    "moves.png": png(190, 105, lambda a, b, f: (250, 250, 250 * f) if (a + 60 * f) % 90 < 45 else (20 + b, 90 * f, 40), 2)}


class Pages(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(s, *a): pass

    def send(s, kind, data):
        s.send_response(200); s.send_header("Content-Type", kind); s.send_header("Content-Length", str(len(data))); s.send_header("Cache-Control", "no-store"); s.end_headers(); s.wfile.write(data)

    def do_GET(s):
        name, _, late = s.path[1:].partition("?")
        if name in PICTURES:
            if late: time.sleep(.4)
            s.send("image/png", PICTURES[name])
        elif name[:1] == "p": s.send("text/html; charset=utf-8", (PAGE % (WIDE, HIGH, WIDE + 100, HIGH + 90, json.dumps([how for _, how in STEPS]), int(name.split("-")[1]), name)).encode())
        else: s.send_error(404)

    def do_POST(s):
        global state
        state = json.loads(s.rfile.read(int(s.headers["Content-Length"]))); s.send("application/json", json.dumps(orders.pop(0) if orders else [""]).encode())


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1


def until(what, seconds=30):
    end = time.time() + seconds * LONG
    while time.time() < end:
        if p.poll() is not None: break
        if what(): return True
        time.sleep(.02)
    ok(False, "the Browser is still there" if p.poll() is not None else "the page answers"); raise SystemExit(1)


def tell(*order): n = state["turn"]; orders.append(order); until(lambda: state["turn"] > n, 60)
def wait(seconds): time.sleep(seconds * LONG)
def go(steps, name): orders.append(["go", f"/p{name}-{steps}"]); until(lambda: state["page"] == f"p{name}-{steps}", 60)


class Image(ctypes.Structure): _fields_ = [("width", ctypes.c_int), ("height", ctypes.c_int), ("offset", ctypes.c_int), ("format", ctypes.c_int), ("data", ctypes.c_void_p), ("order", ctypes.c_int), ("unit", ctypes.c_int), ("bits", ctypes.c_int), ("pad", ctypes.c_int), ("depth", ctypes.c_int), ("line", ctypes.c_int), ("pixel", ctypes.c_int)]
def look():   # what's on the screen where the page is, as soon as the last picture is there: the frame around it is black then
    for _ in range(200):
        i = x.XGetImage(d, x.XDefaultRootWindow(d), left, top, min(WIDE + 100, state["size"][0]), min(HIGH + 50, state["size"][1]), ctypes.c_ulong(0xffffffff), 2); line, data = i.contents.line, ctypes.string_at(i.contents.data, i.contents.line * i.contents.height); x.XDestroyImage(i); at = 9 * line + 4
        if sum(data[at:at + 4]) in (0, 255): break
        time.sleep(.05)
    else: ok(False, "the frame gets black")
    return line, data


def differ(a, b):   # how many pixels, where, and by how much
    line = a[0]; at = [n // 4 for n in range(0, len(a[1]), 4) if a[1][n:n + 4] != b[1][n:n + 4]]; most = max(abs(m - n) for m, n in zip(a[1], b[1])) if at else 0
    if not at or most < 8 and not GIVEN: return ""
    rows, columns = [n // (line // 4) for n in at], [n % (line // 4) for n in at]; return f"{len(at)} pixels differ, at {min(columns)}-{max(columns)},{min(rows)}-{max(rows)}, by {most} at most"


def pictures(what, each="", filter=None):   # how long one takes, in ms
    if filter is not None: tell("filter", filter)
    wait(1); tell("run", each); wait(5); tell("stop"); print(f"      {state['ms']:6.1f} ms for a picture: {what}", flush=True); return state["ms"]


if not B and subprocess.run(["pkg-config", "--exists", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0"]).returncode: print("needs WebKitGTK's headers"); sys.exit(2)
try:
    if not B:
        B = T + "/g4-browser"; flags = subprocess.run(["pkg-config", "--cflags", "--libs", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0", "x11"], capture_output=True, text=True, check=True).stdout.split()
        subprocess.run(["gcc", "-O1", "-w", f"-I{ROOT}/browser", "-o", B, f"{ROOT}/browser/g4-browser.c", f"{ROOT}/browser/reader.c", *flags, "-lm"], check=True)
    x, t = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6"); x.XOpenDisplay.restype = ctypes.c_void_p; x.XDefaultRootWindow.restype = ctypes.c_ulong; x.XGetImage.restype = ctypes.POINTER(Image); d = ctypes.c_void_p(x.XOpenDisplay(None)); now = ctypes.c_ulong(0)
    x.XDestroyImage.argtypes = [ctypes.POINTER(Image)]; x.XGetImage.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_int, ctypes.c_uint, ctypes.c_uint, ctypes.c_ulong, ctypes.c_int]
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); server.daemon_threads = True; server.handle_error = lambda *a: None; threading.Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ, HOME=H, XDG_CONFIG_HOME=H + "/.config", XDG_CACHE_HOME=H + "/.cache", XDG_DATA_HOME=H + "/.local/share")
    p = subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/pfirst-0"], env=env, stdout=subprocess.DEVNULL, stderr=open(os.environ.get("ERR", "/dev/null"), "w"))
    until(lambda: state, 120); wait(1.5); w, h = x.XDisplayWidth(d, 0) // 2, x.XDisplayHeight(d, 0) // 2
    t.XTestFakeMotionEvent(d, -1, w, h, now); t.XTestFakeButtonEvent(d, 1, 1, now); t.XTestFakeButtonEvent(d, 1, 0, now); x.XSync(d, 0); until(lambda: state["at"]); left, top = w - state["at"][0], h - state["at"][1]
    t.XTestFakeMotionEvent(d, -1, x.XDisplayWidth(d, 0) - 2, x.XDisplayHeight(d, 0) - 2, now); x.XSync(d, 0)

    if ONLY != "times":
        rounds = [k for k, (what, _) in enumerate(STEPS) if ONLY in what]; seen = {}; go(0, "steps"); wait(1); tell("run", "")
        for k in range(max(rounds, default=-1) + 1):
            wait(.6); tell("step", k); wait(1.6)
            if k in rounds: tell("stop"); seen[k] = look(); tell("run", "")
        tell("stop"); before = None
        # The new page is painted in full once more before it's looked at: when a picture arrives late, a WebKit without our patch 0297 paints its own place again and not the rim that the blur gives it (browser-blur-rim.py looks at that).
        for k in rounds:
            go(k + 1, "new"); wait(1.4); tell("run", ""); wait(.6); tell("stop"); fresh = look(); wrong = differ(seen[k], fresh); what = STEPS[k][0]; ok(not wrong, what + (": " + wrong if wrong else ""))
            if k and before and k - 1 in rounds: ok(bool(differ(before, fresh)), "   (that can be seen)")
            before = fresh
    if ONLY in ("", "times"):
        go(0, "times"); wait(1); none = pictures("no blur", filter="none"); still = pictures("a still picture under a blur", filter="blur(15px)"); full = pictures("one that changes every time", "each"); tell("step", next(k for k, s in enumerate(STEPS) if s[0] == "text is added")); text = pictures("a still picture and text")
        ok(still - none <= (full - none) / 4 + .5, "a blur that stays the same costs next to nothing"); ok(text - none <= (full - none) / 2 + .5, "with text in it too it costs less than half")
    p.terminate()
finally:
    try: p.kill()
    except NameError: pass
    shutil.rmtree(T, ignore_errors=True)
print("NOTHING TESTED: no case has that name" if not looked else "ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad) if looked else 2)
