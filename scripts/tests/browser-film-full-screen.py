#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A film in full screen is really seen (our engine's patch 0308): looked at on the glass, not asked of the page. WebKit left a film unpainted when its own element is in full screen, for a compositor to show, and our Browser has none: it was black, with its sound, and the page counted its pictures all the same.

  BROWSER=PATH browser-film-full-screen.py      with a G4's own Browser and engine, on the X server there is; about a minute and a half on a G4
  WM=COMMAND   starts this first, for a screen without a window manager: without one nothing goes to full screen
  ONLY=WORDS   some cases: own old box waiting paused poster back ends
  LONG=3       for a slow computer: all waits this many times as long; PICTURES=FOLDER keeps the screens

The film is a second each of red, blue, green and yellow, and goes round. "own": the film's element goes to full screen, as sites do that leave the controls to the browser; "old": by the way the browser's own controls take; "box": a box around it, as sites with controls of their own do."""
import base64, ctypes, http.server, json, os, shutil, subprocess, sys, tempfile, threading, time, zlib
B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1)); T = tempfile.mkdtemp(prefix="fullscreen-", dir=os.environ.get("TMPDIR", "/var/tmp")); KEEP = os.environ.get("PICTURES"); ONLY = os.environ.get("ONLY", "").split(); bad = looked = 0; state = {}; orders = []; p = None
if not B: print("left out: it needs BROWSER=PATH with our engine"); raise SystemExit(77)
FILM = "c-qxgeQXp}5Px^q)>114dK5_@yoMS-Xs@?-rL={my_QOm53$uI29k4c_g!!4?(KGW+g?eKLTb`K#26unlob3!EQ*OF5ECK+69JWw#^47eBtU8uBM~(aY63my?QPp#I1mGfZtm@yd2fC*^JeDF9zqC5jV@Kx6&WEnqBD#D*TFNgTE-xhbzD}I4up^-cf<tbcsv&o%G-rpi2lYOms9Fyz6Ra#af8hQL*rV3UTw6RHa)j$1H0(XcGB5((bs;HEh2)U!#smXx-pKRdNV9+<{PpgazJ2NxcTgU7)Q`cpPNicOpvtEoeohTcFAVol?E;@NQBB{R?1>L3WT>qHkI1lED}<CGX#x9ZO6!M*Cd>xGyc?#hy?W4x}gg;na^m_ZW9W6@cpO(h=$RH++`q-B{7l+l$WJT#N){%yvsnU&b7QIH+ccgXo30Cu3dwJ-3MGQ8cPq2YOd#K4(WEG%-AnOC#aYCydr6FUP^!;u9Pp6R8Chd$LR1z49$vqe!-|g-7qsUdVp8VVt`=4K}Xj;*4}g&OJM&gejHP01<1l@Th-+Lm-sAe9_1gF9}k=Vuf)OO2dyFAR$EqmnZ0WZ?5(vGKCQbyXwAZS%o?;t^X>yZ&6*cIApJ!!rdYb~m(Fzl*FE6)cy)tU#`BeR4Q94oFlaZPD-(03Pocf@Lbuj9Rh8^rEL%*q_w1-fpe;|>EDId)?!8%=$>hM<`kxQ|c&6c#t;MJDnc2Tyro9lCU|!J(W`NX!jK2a08NyUXD`BI-2Lh$bSJp2sDZ`=WI*=3y4;yug+9i>wfdhVjuq5CQ1Yt2|7;05%X=i7rkA4&siHrLbt)-M&@x=^T0vSa$L?y0QVV;X{Jj-Bc{A>^lBqAw%E6Y^*tNfUYb5fU1SbqZe1j8^`CTxr(u-+a4Y93bgE`Y*2tO+dR^8*N8SQZmR2vdy|5!SeP3t^dZ%*QlE=E4AFu%Qu25_O;|5)}e(uzt+9$?z5kC#+TCgbgsoU@^++Mp)HbMHNIX1#N0riAHr|uq6R(#56!qMUtYlaxq}S<7>Jk@??C$kK>wYgBNAapniyPgJ=>5La-i@+BL2#%qz0WnI1ui;6H&F2NfWwaa1O%aWc`_0FH#!E}%uhq&b084Nw>fM?{WVf~p`qUFjrZOU#G>rKltxZc$X&O)aVbZ6#fxn=Pxbs4#q}*)pv2Bu@Bt*zjZ1HVvpo^ca9OK0J0<y07spuSKy8UpGPz1q>Sq`uw<!9)<P$%7Ij=UUTLWY<VRRx<OR1B&v`iC<n+O=;GQS`!tuR8|rr<>Fq)DlOsbP4tr1Rd*NhvXhHSyXUnetzNBNYFxd80@_gs1X5>CLU8&t6eEFh`rW`@8;@s2xgb#LX{_YI@4-wivTdF%evS%xD)805C)E`Q`wjOz!DC6pntf@VWJdL!0gtkYQ41{9uEX(dpn(~jp>Z76lp8CnfbCP3-_e?}n3b6+e(k+PN^;1nmV+wK6ZsU@LP?96>_aM&=6R|VLf!I06hUhCzi&$<UQeN$h+q~-2oQUfw#G6hV`|OAV7NR9N(mx61ZA&3eIT2UJ5c#3LYbk_x*_`A^MGazc>Z}E0GBu=kBg$Am^3%}uoHf<g@>euhXR&hUGrmoU_O{-pFMO{bTYU8@%Dg;fZ@Br~io7RAGQ9}ZZY&J0dit%CLrXV2!0a`q&0dx>drf!9p2J4^>@_*F=S191_8eZ_RrZ|uzHRn!sBd`bK<%Veg@c~osx}N~Y@4-VLEe$`?wR90P7L)I0KPPN1=VC1&7`?-_0IzpS9X_pk8VjtV}9EBz3hzNT6_FnO^ev!L>#gs-c5VM&N&h1?T8=JM%?X;#%z21o=l6VcOs(pJGmw;qSuMoW4G~9+8mv5*1;wF4ZD2P4J%BYb>f&zHSLa*ljaQ*gTegOQx|?L9ymL2aPEa~j}<<T4+f{t`u-a<?bGM>ty{IOV!_+P-j&FelihPt+P!q%Cf_|?u&n<>du;ss_ITr7+hfx|ZI6wA0bqA{=l"
COLOURS = {"red": (200, 48, 50), "blue": (50, 79, 200), "green": (48, 158, 80), "yellow": (201, 178, 51), "the poster's violet": (150, 40, 200), "black": (0, 0, 0)}
PAGE = """<!DOCTYPE html><title>film</title><style>body { margin: 0; background: #cde } video { width: 480px; height: 270px; display: block } #box { width: 480px; margin: 30px } #box:fullscreen { margin: 0; width: 100%; height: 100%; background: #000 } #box:fullscreen video { width: 100%; height: 100% }</style>
<div id="box"><video id="film" muted loop preload="auto"></video></div><p>Under the film</p><script>
const film = document.getElementById("film"), box = document.getElementById("box"); let turn = 0, error = ""; const wait = (ms) => new Promise((done) => setTimeout(done, ms)), once = (who, what) => new Promise((done) => who.addEventListener(what, done, { once: true }));
const inside = async (on) => { for (let k = 0; k < 100 && !!(document.fullscreenElement || film.webkitDisplayingFullscreen) !== on; k++) await wait(50); await wait(300); };
const orders = { load: async (poster) => { if (poster) film.poster = poster; const there = once(film, "loadeddata"); film.src = "film.mp4"; await there; }, to: async (t) => { const there = once(film, "seeked"); film.currentTime = t; await there; await wait(200); }, play: async () => { await once(window, "click"); await film.play(); }, pause: async () => { film.pause(); await wait(200); },
  go: async (how) => { await once(window, "click"); if (how === "old") film.webkitEnterFullscreen(); else (how === "box" ? box : film).requestFullscreen().catch((e) => { error = "" + e; }); await inside(true); }, leave: async () => { if (document.fullscreenElement) document.exitFullscreen(); else film.webkitExitFullscreen(); await inside(false); } };
(async () => { for (;;) { const [what, ...how] = await (await fetch("/talk", { method: "POST", body: JSON.stringify({ turn, error, at: film.currentTime, paused: film.paused, full: !!(document.fullscreenElement || film.webkitDisplayingFullscreen), inner: [innerWidth, innerHeight] }) })).json(); if (what) { try { await orders[what](...how); } catch (e) { error = what + ": " + e; } turn++; } else await wait(80); } })();
</script>"""
POSTER = "data:image/svg+xml," + "%3Csvg xmlns='http://www.w3.org/2000/svg' width='480' height='270'%3E%3Crect width='480' height='270' fill='rgb(150,40,200)'/%3E%3C/svg%3E"


class Pages(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(s, *a): pass

    def send(s, kind, data, code=200, *more):
        s.send_response(code); s.send_header("Content-Type", kind); s.send_header("Content-Length", str(len(data))); s.send_header("Accept-Ranges", "bytes"); [s.send_header(*m) for m in more]; s.end_headers(); s.wfile.write(data)

    def do_GET(s):
        if s.path != "/film.mp4": s.send("text/html; charset=utf-8", PAGE.encode()); return
        data = zlib.decompress(base64.b85decode(FILM)); part = s.headers.get("Range", "")
        if part.startswith("bytes="): a, _, b = part[6:].partition("-"); a, b = int(a or 0), min(int(b or len(data)), len(data) - 1); s.send("video/mp4", data[a:b + 1], 206, ("Content-Range", f"bytes {a}-{b}/{len(data)}"))
        else: s.send("video/mp4", data)

    def do_POST(s):
        global state
        state = json.loads(s.rfile.read(int(s.headers["Content-Length"]))); s.send("application/json", json.dumps(orders.pop(0) if orders else [""]).encode())


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1


def until(what, seconds, name):
    end = time.time() + seconds * LONG
    while time.time() < end and p.poll() is None and not state.get("error"):
        if what(): return
        time.sleep(.02)
    ok(False, name + ": " + str(state.get("error") or ("the Browser is gone" if p.poll() is not None else "too late " + str(state)))); raise SystemExit(1)


class Image(ctypes.Structure): _fields_ = [(n, ctypes.c_int) for n in ("width", "height", "offset", "format")] + [("data", ctypes.c_void_p)] + [(n, ctypes.c_int) for n in ("order", "unit", "bits", "pad", "depth", "line")]
x, X = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6"); x.XOpenDisplay.restype = ctypes.c_void_p; x.XDefaultRootWindow.restype = ctypes.c_ulong; x.XGetImage.restype = ctypes.POINTER(Image); x.XDestroyImage.argtypes = [ctypes.POINTER(Image)]
d = ctypes.c_void_p(x.XOpenDisplay(None)); now = ctypes.c_ulong(0); W, H = x.XDisplayWidth(d, 0), x.XDisplayHeight(d, 0)
def click(px, py): X.XTestFakeMotionEvent(d, -1, px, py, now); X.XTestFakeButtonEvent(d, 1, 1, now); X.XTestFakeButtonEvent(d, 1, 0, now); x.XSync(d, 0)


def seen(name=None, l=None, t=None, w=None, h=None):   # which of the film's colours is on the glass there, all over; or what else
    l, t, w, h = (W // 4, H * 3 // 8, W // 2, H // 4) if l is None else (l, t, w, h); q = x.XGetImage(d, ctypes.c_ulong(x.XDefaultRootWindow(d)), l, t, w, h, ctypes.c_ulong(0xffffffff), 2); i = q.contents; b = ctypes.string_at(i.data, i.line * h); big = i.order; x.XDestroyImage(q)
    if name and KEEP: open(f"{KEEP}/{name.replace(' ', '-')}.ppm", "wb").write(b"P6 %d %d 255\n" % (w, h) + b"".join(b[k + 1:k + 4] if big else b[k:k + 3][::-1] for k in range(0, len(b), 4)))
    there = {b[k:k + 4][1:4] if big else b[k:k + 4][2::-1] for k in range(0, len(b), 4 * 7)}
    for c, want in COLOURS.items():
        if all(max(abs(m - n) for m, n in zip(v, want)) < 26 for v in there): return c
    return f"{len(there)} colours, such as {tuple(next(iter(there)))}"


def do(what, *how):   # what only a person may do waits for a click
    global clicked
    n = state["turn"]; orders.append([what, *how])
    if what in ("go", "play"): time.sleep(.5 * LONG); clicked = time.time(); click(W // 2, H * 3 // 4)
    until(lambda: state["turn"] > n, 40, what); time.sleep(.5 * LONG)


def plays(name, seconds=5):   # the film goes on, on the glass
    looks = []; end = time.time() + seconds * LONG
    while time.time() < end: looks.append(seen(None if looks else name)); time.sleep(.15)
    strange = {c for c in looks if c not in list(COLOURS)[:4]}; ok(len(set(looks) - strange) >= 3 and sum(c in strange for c in looks) * 5 <= len(looks), f"{name}: {len(looks)} looks: " + ", ".join(f"{c} {looks.count(c)}" for c in dict.fromkeys(looks)))


def is_(name, *want): c = seen(name); ok(c in want, f"{name}: {c}, awaited {' or '.join(want)}")


def round_(name):
    global p, state
    state = {}; orders.clear(); home = tempfile.mkdtemp(dir=T); env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=home + "/.config", XDG_CACHE_HOME=home + "/.cache", XDG_DATA_HOME=home + "/.local/share"); p = subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    until(lambda: "turn" in state, 60, "the page is there"); time.sleep(2 * LONG); do("load", POSTER if name == "poster" else "")
    if name in ("own", "old", "box"):
        do("play"); do("go", name)
        while state["inner"][0] != W and time.time() < clicked + 6 * LONG: time.sleep(.05)   # (it says that it's in full screen before the window has grown)
        ok(state["inner"][0] == W, f"{name}: the page is {state['inner']} on a screen of {W} x {H}, {time.time() - clicked:.1f} s after the click"); plays(f"{name} in full screen"); do("leave")
    elif name == "waiting": do("go", "own"); is_("full screen before it has begun", "red"); do("play"); plays("begun in full screen"); do("leave")
    elif name == "paused": do("to", 1.5); do("go", "own"); is_("full screen while it stands still", "blue"); do("to", 2.5); is_("another place in the film", "green"); do("play"); plays("goes on in full screen"); do("pause"); do("to", 3.5); is_("paused in full screen", "yellow"); do("leave")
    elif name == "poster": do("go", "own"); is_("the poster in full screen", "the poster's violet"); do("play"); plays("begun after the poster"); do("leave")
    elif name == "back":
        do("play")
        for k in (1, 2, 3): do("go", "own"); plays(f"there, time {k}", 3.5); do("leave"); do("pause"); do("to", 1.5); time.sleep(LONG); c = page(); ok(c, f"back in the page, time {k}: the film is where it was"); do("play")
    elif name == "ends":   # the page's process ends while it has the whole screen; the Browser opens the page again by itself, or says so, and F5 does it
        do("play"); do("go", "own"); state = {}; [os.kill(q, 6) for q in kids()]; time.sleep(6 * LONG); k = x.XKeysymToKeycode(d, ctypes.c_ulong(0xffc2)); "turn" in state or [X.XTestFakeKeyEvent(d, k, down, now) for down in (1, 0)]; x.XSync(d, 0); until(lambda: "turn" in state, 60, "the page is there again"); time.sleep(3 * LONG); ok(not state["full"] and state["inner"][0] < W, f"after the page's end: {state['inner']}"); do("load", ""); do("play"); do("go", "own"); plays("the same tab once more"); do("leave")
    if p.poll() is None: p.terminate()
    try: p.wait(15 * LONG)
    except subprocess.TimeoutExpired: ok(False, f"{name}: the Browser doesn't end"); p.kill(); p.wait()
    time.sleep(LONG)


def kids():   # this Browser's page processes
    all_ = {}
    for q in filter(str.isdigit, os.listdir("/proc")):
        try: f = open(f"/proc/{q}/stat").read(); all_[int(q)] = (int(f.rsplit(")", 1)[1].split()[1]), f)
        except OSError: pass
    def under(q): return q == p.pid or q in all_ and under(all_[q][0])
    return [q for q, (_, f) in all_.items() if "(WebKitWebProces" in f and under(q)]


def page():   # a blue film of 480 x 270 somewhere on the screen
    q = x.XGetImage(d, ctypes.c_ulong(x.XDefaultRootWindow(d)), 0, 0, W, H, ctypes.c_ulong(0xffffffff), 2); i = q.contents; b = ctypes.string_at(i.data, i.line * H); big = i.order; x.XDestroyImage(q); n = 0
    for r in range(0, H, 3): v = b[r * 4 * W:(r + 1) * 4 * W]; n += sum(max(abs(m - q) for m, q in zip(v[k + 1:k + 4] if big else v[k:k + 3][::-1], COLOURS["blue"])) < 26 for k in range(0, len(v), 12))
    return 13000 < n < 15800   # a ninth of its points


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start(); manager = None
try:
    if os.environ.get("WM"): manager = subprocess.Popen(os.environ["WM"].split(), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); time.sleep(3 * LONG); ok(manager.poll() is None, f"{os.environ['WM']} runs")
    for name in ("own", "old", "box", "waiting", "paused", "poster", "back", "ends"):
        if not ONLY or name in ONLY:
            try: round_(name)
            except SystemExit: p.poll() is None and (p.kill(), p.wait())
finally:
    if p and p.poll() is None: p.kill()
    if manager and manager.poll() is None: manager.terminate()
    shutil.rmtree(T, ignore_errors=True)
print("NOTHING TESTED: no case has that name" if not looked else f"{bad} FAILED" if bad else "all right"); sys.exit(bool(bad) if looked else 2)
