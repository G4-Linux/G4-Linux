#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A film in a page has the right picture at each place, on the screen and in a canvas, and the page's process does no more for it than it must (our engine's patches 0299 and 0300).

  browser-film-shown.py               with a Browser built here from browser/g4-browser.c, on this computer's own WebKitGTK; needs Xvfb and a compiler; only the pictures
  BROWSER=PATH browser-film-shown.py  with that one, on the X server and the message bus there are (for a G4's own Browser and engine); the threads too
  LONG=3                              for a slow computer: all waits this many times as long

The film (H.264, 320x180, 24 pictures a second, with pictures that no other is built on) is red for a second, then blue, green and yellow. While it's shown, the engine without 0299 has a thread "appsrc..." that turns each
picture into what it was already, and without 0300 one processor has two threads that decode. WTF_numberOfProcessorCores, a variable of WebKit's own, says how many processors there are supposed to be."""
import base64, collections, ctypes, http.server, json, os, shutil, subprocess, sys, tempfile, threading, time, zlib
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); GIVEN = B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1))
if not B and not os.environ.get("SHOWN_TEST"):
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, SHOWN_TEST="1")).returncode)
T = tempfile.mkdtemp(prefix="shown-", dir=os.environ.get("TMPDIR", "/var/tmp")); bad = 0; state = {}; orders = []; COLOURS = [("red", (200, 50, 50)), ("blue", (50, 80, 200)), ("green", (50, 160, 80)), ("yellow", (200, 180, 50))]
# ffmpeg, four times color=c=...:s=320x180:r=24:d=1 after one another, -c:v libx264 -profile:v main -bf 2 -g 48 -movflags +faststart
FILM = "c-qxgeQXp}5Px^q)>114dK5_@yoMS-Xs@?-rL={my_QOm53$uI29k4c_g!!4?(KGW+g?eKLTb`K#26unlob3!EQ*OF5ECK+69JWw#^47eBtU8uBM~(aY63my?QPp#I1mGfZtm@yd2fC*^JeDF9zqC5jV@Kx6&WEnqBD#D*TFNgTE-xhbzD}I4up^-cf<tbcsv&o%G-rpi2lYOms9Fyz6Ra#af8hQL*rV3UTw6RHa)j$1H0(XcGB5((bs;HEh2)U!#smXx-pKRdNV9+<{PpgazJ2NxcTgU7)Q`cpPNicOpvtEoeohTcFAVol?E;@NQBB{R?1>L3WT>qHkI1lED}<CGX#x9ZO6!M*Cd>xGyc?#hy?W4x}gg;na^m_ZW9W6@cpO(h=$RH++`q-B{7l+l$WJT#N){%yvsnU&b7QIH+ccgXo30Cu3dwJ-3MGQ8cPq2YOd#K4(WEG%-AnOC#aYCydr6FUP^!;u9Pp6R8Chd$LR1z49$vqe!-|g-7qsUdVp8VVt`=4K}Xj;*4}g&OJM&gejHP01<1l@Th-+Lm-sAe9_1gF9}k=Vuf)OO2dyFAR$EqmnZ0WZ?5(vGKCQbyXwAZS%o?;t^X>yZ&6*cIApJ!!rdYb~m(Fzl*FE6)cy)tU#`BeR4Q94oFlaZPD-(03Pocf@Lbuj9Rh8^rEL%*q_w1-fpe;|>EDId)?!8%=$>hM<`kxQ|c&6c#t;MJDnc2Tyro9lCU|!J(W`NX!jK2a08NyUXD`BI-2Lh$bSJp2sDZ`=WI*=3y4;yug+9i>wfdhVjuq5CQ1Yt2|7;05%X=i7rkA4&siHrLbt)-M&@x=^T0vSa$L?y0QVV;X{Jj-Bc{A>^lBqAw%E6Y^*tNfUYb5fU1SbqZe1j8^`CTxr(u-+a4Y93bgE`Y*2tO+dR^8*N8SQZmR2vdy|5!SeP3t^dZ%*QlE=E4AFu%Qu25_O;|5)}e(uzt+9$?z5kC#+TCgbgsoU@^++Mp)HbMHNIX1#N0riAHr|uq6R(#56!qMUtYlaxq}S<7>Jk@??C$kK>wYgBNAapniyPgJ=>5La-i@+BL2#%qz0WnI1ui;6H&F2NfWwaa1O%aWc`_0FH#!E}%uhq&b084Nw>fM?{WVf~p`qUFjrZOU#G>rKltxZc$X&O)aVbZ6#fxn=Pxbs4#q}*)pv2Bu@Bt*zjZ1HVvpo^ca9OK0J0<y07spuSKy8UpGPz1q>Sq`uw<!9)<P$%7Ij=UUTLWY<VRRx<OR1B&v`iC<n+O=;GQS`!tuR8|rr<>Fq)DlOsbP4tr1Rd*NhvXhHSyXUnetzNBNYFxd80@_gs1X5>CLU8&t6eEFh`rW`@8;@s2xgb#LX{_YI@4-wivTdF%evS%xD)805C)E`Q`wjOz!DC6pntf@VWJdL!0gtkYQ41{9uEX(dpn(~jp>Z76lp8CnfbCP3-_e?}n3b6+e(k+PN^;1nmV+wK6ZsU@LP?96>_aM&=6R|VLf!I06hUhCzi&$<UQeN$h+q~-2oQUfw#G6hV`|OAV7NR9N(mx61ZA&3eIT2UJ5c#3LYbk_x*_`A^MGazc>Z}E0GBu=kBg$Am^3%}uoHf<g@>euhXR&hUGrmoU_O{-pFMO{bTYU8@%Dg;fZ@Br~io7RAGQ9}ZZY&J0dit%CLrXV2!0a`q&0dx>drf!9p2J4^>@_*F=S191_8eZ_RrZ|uzHRn!sBd`bK<%Veg@c~osx}N~Y@4-VLEe$`?wR90P7L)I0KPPN1=VC1&7`?-_0IzpS9X_pk8VjtV}9EBz3hzNT6_FnO^ev!L>#gs-c5VM&N&h1?T8=JM%?X;#%z21o=l6VcOs(pJGmw;qSuMoW4G~9+8mv5*1;wF4ZD2P4J%BYb>f&zHSLa*ljaQ*gTegOQx|?L9ymL2aPEa~j}<<T4+f{t`u-a<?bGM>ty{IOV!_+P-j&FelihPt+P!q%Cf_|?u&n<>du;ss_ITr7+hfx|ZI6wA0bqA{=l"
PAGE = """<!DOCTYPE html><title>film</title><style>body { margin: 0; background: #ddd }</style><video id="film" muted width="640" height="360" src="film.mp4"></video><canvas id="canvas" width="32" height="18"></canvas><script>
const film = document.getElementById("film"), pen = document.getElementById("canvas").getContext("2d", { willReadFrequently: true }); let turn = 0, colour = null, error = "";
const orders = { to: async (t) => { film.pause(); const there = new Promise((done) => film.addEventListener("seeked", done, { once: true })); film.currentTime = t; await there; for (let k = 0; k < 6; k++) await new Promise((done) => requestAnimationFrame(done));
  pen.fillStyle = "#fff"; pen.fillRect(0, 0, 32, 18); pen.drawImage(film, 0, 0, 32, 18); colour = [...pen.getImageData(16, 9, 1, 1).data].slice(0, 3); } };
film.addEventListener("error", () => { error = film.error.message || "the film's error " + film.error.code; });
const talk = async () => { for (;;) { const [what, ...how] = await (await fetch("/talk", { method: "POST", body: JSON.stringify({ turn, colour, error, ready: film.readyState, at: film.currentTime }) })).json();
  if (what) { await orders[what](...how); turn++; } else await new Promise((done) => setTimeout(done, 40)); } };
talk();
</script>"""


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
    global bad
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good


def until(what, seconds, name):
    end = time.time() + seconds * LONG
    while time.time() < end and p.poll() is None and not state.get("error"):
        if what(): return True
        time.sleep(.02)
    ok(False, name + (": " + state["error"] if state.get("error") else ": the Browser is gone" if p.poll() is not None else f": not after {seconds * LONG:.0f} s")); raise SystemExit(1)


class Image(ctypes.Structure): _fields_ = [("width", ctypes.c_int), ("height", ctypes.c_int), ("offset", ctypes.c_int), ("format", ctypes.c_int), ("data", ctypes.c_void_p), ("order", ctypes.c_int), ("unit", ctypes.c_int), ("bits", ctypes.c_int), ("pad", ctypes.c_int), ("depth", ctypes.c_int), ("line", ctypes.c_int)]
near = lambda a, b: max(abs(m - n) for m, n in zip(a, b)) < 24
def on_screen(colour):   # how much of the film's place has it, in per cent (each fourth pixel of each fourth line)
    w, h = x.XDisplayWidth(d, 0), x.XDisplayHeight(d, 0); q = x.XGetImage(d, x.XDefaultRootWindow(d), 0, 0, w, h, ctypes.c_ulong(0xffffffff), 2); i = q.contents; data = ctypes.string_at(i.data, i.line * i.height); x.XDestroyImage(q); seen = collections.Counter()
    for row in range(0, h, 4): line = data[row * i.line:row * i.line + 4 * w]; seen.update(line[k:k + 4] for k in range(0, len(line), 16))
    if sys.byteorder == "big" and not i.order: colour = (colour[1], colour[0], 255)   # a G4's program under emulation on a PC's X server: its pictures arrive with each pixel's bytes the other way round, the page's as well as the film's
    return 100 * sum(n for c, n in seen.items() if near((c[1:4] if i.order else c[2::-1]), colour)) / (160 * 90)


def threads():   # the names of all threads of the pages' processes that belong to this Browser
    names = []; parent = {}
    for q in filter(str.isdigit, os.listdir("/proc")):
        try: parent[int(q)] = int(open(f"/proc/{q}/stat").read().rsplit(")", 1)[1].split()[1])
        except OSError: pass
    for q in parent:
        up = q
        while up > 1 and up != p.pid: up = parent.get(up, 0)
        try: names += [open(f"/proc/{q}/task/{t}/comm").read().strip() for t in os.listdir(f"/proc/{q}/task")] if up == p.pid and q != p.pid else []
        except OSError: pass
    return names


def round_(cores):
    global p, state
    state = {}; orders.clear(); H = tempfile.mkdtemp(dir=T); env = dict(os.environ, HOME=H, XDG_CONFIG_HOME=H + "/.config", XDG_CACHE_HOME=H + "/.cache", XDG_DATA_HOME=H + "/.local/share", MALLOC_PERTURB_="90", WTF_numberOfProcessorCores=str(cores))
    p = subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/"], env=env, stdout=subprocess.DEVNULL, stderr=open(os.environ.get("ERR", "/dev/null"), "w")); names = set(); most = 0
    until(lambda: state.get("ready", 0) >= 2, 90, "the film is there")
    for t in (0.5, 2.5, 1.5, 3.5, 0.1, 3.9, 2.04, 1.96):
        n = state["turn"]; name, colour = COLOURS[int(t)]; orders.append(["to", t]); until(lambda: state["turn"] > n, 60, f"{t} s is found")
        got = threads(); names.update(got); most = max(most, sum(":df" in g or ":h264" in g for g in got)); time.sleep(.3 * LONG); share = on_screen(colour)
        ok(near(state["colour"], colour) and share > 97, f"at {t} s it's {name}: in a canvas {tuple(state['colour'])}, on the screen {share:.0f} % of its place")
    if GIVEN:
        ok(any("queue" in n for n in names), f"{len(names)} different threads are seen, the film's among them")
        again = sorted(n for n in names if n.startswith("appsrc")); ok(not again, "no picture goes through a second pipeline" + (f": there's a thread {again[0]}" if again else ""))
        ok(most == 0 if cores == 1 else most == cores, f"{most} threads beside the film's own decode it, with {cores} processor{'s' if cores > 1 else ''}")
    p.terminate()
    try: p.wait(20 * LONG)
    except subprocess.TimeoutExpired: p.kill()


if not B and subprocess.run(["pkg-config", "--exists", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0"]).returncode: print("needs WebKitGTK's headers"); sys.exit(2)
try:
    if not B:
        B = T + "/g4-browser"; flags = subprocess.run(["pkg-config", "--cflags", "--libs", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0", "x11"], capture_output=True, text=True, check=True).stdout.split()
        subprocess.run(["gcc", "-O1", "-w", f"-I{ROOT}/browser", "-o", B, f"{ROOT}/browser/g4-browser.c", f"{ROOT}/browser/reader.c", *flags, "-lm"], check=True)
    x = ctypes.CDLL("libX11.so.6"); x.XOpenDisplay.restype = ctypes.c_void_p; x.XDefaultRootWindow.restype = ctypes.c_ulong; x.XGetImage.restype = ctypes.POINTER(Image); x.XGetImage.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_int, ctypes.c_uint, ctypes.c_uint, ctypes.c_ulong, ctypes.c_int]; d = ctypes.c_void_p(x.XOpenDisplay(None))
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); server.daemon_threads = True; server.handle_error = lambda *a: None; threading.Thread(target=server.serve_forever, daemon=True).start()
    for cores in (1, 2) if GIVEN else (1,): print(f"with {cores} processor{'s' if cores > 1 else ''}:", flush=True); round_(cores)
finally:
    try: p.kill()
    except NameError: pass
    shutil.rmtree(T, ignore_errors=True)
print("ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad))
