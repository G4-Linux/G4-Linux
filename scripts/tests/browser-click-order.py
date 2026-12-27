#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""On a page that's behind with its work, letters, clicks and drags arrive in the order in which the person did them (our engine's patch 0285).

  browser-click-order.py               with a Browser built here from browser/g4-browser.c, on this computer's own WebKitGTK; needs Xvfb and a compiler
  BROWSER=PATH browser-click-order.py  with that one, on the X server and the message bus there are (for a G4's own Browser and engine)
  HANDS=PROGRAM                        sends the keys and clicks: it's given "down a", "up a", "move X Y", "press 1", "release 1", "window", a line each, and says "ok" to each

The page takes SLOW ms (200) for each key and each press. WebKit keeps keys and mouse events in two lines and sends the next one of each when the page has answered the one before, so
a click overtook the letters that waited, and they were written where it had put the cursor. Rounds 1 to 3 fail on a WebKit without the patch (2.54.5 too).
1. ten letters, a click in another line, three letters        2. a double click on a word, and at once the letters that replace it
3. five letters, a word marked by dragging, one letter in its place        4. moves of the mouse and its wheel don't wait for letters
5. five letters and a click with the right button: its menu comes after them, and when it's closed a letter still arrives
6. the page's process ends while letters and a click wait: the page loaded again takes clicks and letters"""
import ctypes, http.server, json, os, shutil, signal, subprocess, sys, tempfile, threading, time
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); B = os.environ.get("BROWSER"); SLOW = int(os.environ.get("SLOW", 200)); LONG = float(os.environ.get("LONG", 1))
if not B and not os.environ.get("ORDER_TEST"):
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, ORDER_TEST="1")).returncode)
T = tempfile.mkdtemp(prefix="order-", dir=os.environ.get("TMPDIR", "/var/tmp")); H = T + "/home"; os.makedirs(H); state = {}; bad = 0

PAGE = """<!DOCTYPE html><html><head><title>order</title><style>body { margin: 0 } textarea { font: 20px/30px monospace; width: 600px; height: 300px; border: 0; padding: 0; margin: 0; resize: none; display: block }
#more { height: 3000px }</style></head><body><textarea id="t" spellcheck="false" autocomplete="off"></textarea><div id="more"></div><script>
const t = document.getElementById("t"), log = [], slow = %d; t.value = "one\\ntwo\\nthree\\nfour\\nfive"; let turn = 0;
const say = () => fetch("/say", { method: "POST", body: JSON.stringify({ page: %d, turn: ++turn, log, text: t.value }) });
const busy = () => { const end = performance.now() + slow; while (performance.now() < end); };
for (const [k, what] of [["keydown", e => e.key], ["mousedown", e => [e.clientX, e.clientY]], ["mouseup", e => 0], ["mousemove", e => 0], ["wheel", e => 0], ["contextmenu", e => 0], ["input", e => 0]])
	addEventListener(k, e => { log.push([k, what(e)]); if (k == "keydown" || k == "mousedown") busy(); setTimeout(say, 0); }, { capture: true, passive: true });
addEventListener("load", say);
</script></body></html>"""
pages = 0


class Pages(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass

    def do_GET(s):
        global pages
        if s.path != "/": s.send_error(404); return
        pages += 1; d = (PAGE % (SLOW, pages)).encode(); s.send_response(200); s.send_header("Content-Type", "text/html; charset=utf-8"); s.send_header("Content-Length", str(len(d))); s.send_header("Cache-Control", "no-store"); s.end_headers(); s.wfile.write(d)

    def do_POST(s):
        global state
        d = json.loads(s.rfile.read(int(s.headers["Content-Length"]))); s.send_response(200); s.send_header("Content-Length", "0"); s.end_headers()
        if (d["page"], d["turn"]) > (state.get("page", 0), state.get("turn", 0)): state = d


def ok(good, what):
    global bad
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good


def until(what, seconds=30):
    end = time.time() + seconds * LONG
    while time.time() < end:
        if what(): return True
        time.sleep(.05)
    return False


def quiet(seconds=1.5):   # (the page has said nothing new for so long)
    was, since, end = None, time.time(), time.time() + 60 * LONG
    while time.time() - since < seconds * LONG and time.time() < end:
        now = (state.get("page"), state.get("turn"))
        if now != was: was, since = now, time.time()
        time.sleep(.05)


class Hands:   # XTEST by itself, or the program that HANDS names
    def __init__(s):
        s.p = None
        if os.environ.get("HANDS"): s.p = subprocess.Popen([os.environ["HANDS"], os.environ.get("G4KIT", "")], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1); s.heard(); return
        s.x, s.t = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6"); s.x.XOpenDisplay.restype = ctypes.c_void_p; s.x.XStringToKeysym.restype = ctypes.c_ulong; s.d = ctypes.c_void_p(s.x.XOpenDisplay(None))

    def heard(s):
        l = s.p.stdout.readline().strip()
        if not l.startswith("ok"): print("   " + (l or "STOPPED: no hands"), flush=True); end_all(); os._exit(3)
        return l[3:]

    def do(s, line):
        if s.p: s.p.stdin.write(line + "\n"); return s.heard()
        what, *a = line.split(); now = ctypes.c_ulong(0)
        if what == "window": return f"0 0 {s.x.XDisplayWidth(s.d, 0)} {s.x.XDisplayHeight(s.d, 0)}"
        if what == "move": s.t.XTestFakeMotionEvent(s.d, -1, int(a[0]), int(a[1]), now)
        elif what in ("press", "release"): s.t.XTestFakeButtonEvent(s.d, int(a[0]), what == "press", now)
        else: s.t.XTestFakeKeyEvent(s.d, s.x.XKeysymToKeycode(s.d, ctypes.c_ulong(s.x.XStringToKeysym(a[0].encode()))), what == "down", now)
        s.x.XSync(s.d, 0)


def end_all(): p.kill(); shutil.rmtree(T, ignore_errors=True)
def do(line): hands.do(line); time.sleep(.01)
def key(name, held=None):
    for k in ([held] if held else []) + [name]: do("down " + k)
    for k in [name] + ([held] if held else []): do("up " + k)


def go(x, y): do(f"move {at[0] + x} {at[1] + y}")
def click(x, line, times=1, button=1):
    go(x, 30 * line + 15)
    for _ in range(times): do(f"press {button}"); do(f"release {button}")


def fresh():   # the page from its beginning, with the cursor at the end of the first line
    n = pages; key("r", "Control_L"); until(lambda: state.get("page", 0) > n); quiet(); click(400, 0); quiet()


def lines(want, what): quiet(); got = state["text"].split("\n"); ok(got == want, what if got == want else f"{what}: {got}")


if not B and subprocess.run(["pkg-config", "--exists", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0"]).returncode: print("needs WebKitGTK's headers"); sys.exit(2)
try:
    if not B:
        B = T + "/g4-browser"; flags = subprocess.run(["pkg-config", "--cflags", "--libs", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0", "x11"], capture_output=True, text=True, check=True).stdout.split()
        subprocess.run(["gcc", "-O1", "-w", f"-I{ROOT}/browser", "-o", B, f"{ROOT}/browser/g4-browser.c", f"{ROOT}/browser/reader.c", *flags, "-lm"], check=True)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); threading.Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ, HOME=H, XDG_CONFIG_HOME=H + "/.config", XDG_CACHE_HOME=H + "/.cache", XDG_DATA_HOME=H + "/.local/share", G4_ORDER_TEST=T)
    p = subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    ok(until(lambda: state, 120), "the page came"); quiet(); hands = Hands(); x, y, w, h = map(int, hands.do("window").split()); w, h = x + w // 2, y + h // 2
    for l in (f"move {w} {h}", "press 1", "release 1"): do(l)
    pressed = lambda: [v for k, v in state["log"] if k == "mousedown"]
    if not until(pressed): ok(False, "a click arrives"); raise SystemExit(1)
    at = [w - pressed()[0][0], h - pressed()[0][1]]; quiet()

    fresh()
    for k in "abcdefghij": key(k)
    click(400, 3)
    for k in "xyz": key(k)
    lines(["oneabcdefghij", "two", "three", "fourxyz", "five"], "ten letters, a click in another line, three letters: each where it belongs")
    fresh(); click(20, 2, 2)
    for k in "new": key(k)
    lines(["one", "two", "new", "four", "five"], "the letters after a double click replace the word")
    fresh()
    for k in "abcde": key(k)
    go(1, 105); do("press 1")
    for x in (10, 25, 60, 200): go(x, 105)
    do("release 1"); key("z")
    lines(["oneabcde", "two", "three", "z", "five"], "five letters, a word marked by dragging, one letter in its place")
    fresh(); n = len(state["log"])
    for k in "abcdefghij": key(k)
    for i in range(5): go(300 + 10 * i, 200)
    do("press 5"); do("release 5"); lines(["oneabcdefghij", "two", "three", "four", "five"], "ten letters, moves and the wheel: the text is right")
    seen = [k for k, _ in state["log"][n:]]; last = max(i for i, k in enumerate(seen) if k == "keydown")
    for k, what in (("mousemove", "a move of the mouse"), ("wheel", "the wheel")): ok(k in seen and seen.index(k) < last, f"{what} doesn't wait for the letters")
    fresh(); n = len(state["log"])
    for k in "abcde": key(k)
    click(400, 0, button=3); quiet(); seen = [k for k, _ in state["log"][n:]]; ok("contextmenu" in seen and seen[:seen.index("contextmenu")].count("keydown") == 5, "the right button's menu comes after the five letters")
    key("Escape"); time.sleep(.5 * LONG); key("q"); quiet(); ok("abcde" in state["text"] and "q" in state["text"], "and when it's closed, a letter arrives")
    fresh()
    for k in "abcdefghij": key(k)
    click(400, 3); key("x"); mine = []
    for q in filter(str.isdigit, os.listdir("/proc")):
        try:
            if b"WebKitWebProcess" in open(f"/proc/{q}/cmdline", "rb").read() and f"G4_ORDER_TEST={T}".encode() in open(f"/proc/{q}/environ", "rb").read(): mine.append(int(q))
        except OSError: pass
    for q in mine: os.kill(q, signal.SIGKILL)
    ok(mine, "the page's process ends while letters and a click wait"); time.sleep(3 * LONG); fresh(); key("a"); click(400, 3); key("x")
    lines(["onea", "two", "three", "fourx", "five"], "loaded again, the page takes clicks and letters"); p.terminate()
finally:
    try: p.kill()
    except NameError: pass
    shutil.rmtree(T, ignore_errors=True)
print("ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad))
