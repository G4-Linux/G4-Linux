#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A tab that nobody sees gives way: the page in front has the processor to itself, however busy the other one is (browser/giveway.h).

  browser-give-way.py               with a Browser built here; needs Xvfb, WebKitGTK's headers, a compiler, and sudo or root for the limit (below)
  BROWSER=PATH browser-give-way.py  with that one, on the X server and the message bus there are (for a G4's own Browser)
  HANDS=PROGRAM                     sends the key and the click, as in browser-click-order.py

The front page types to itself, letters of about 100 ms of work each, as on a G4 (it finds out first how many steps that is there; each step costs the same), and measures how long each takes, wall clock. The second tab computes without a pause, in its page and in
a worker (not with WebKit 2.54 and later, which gives new threads the usual priority itself: giveway.h; there only the page's first thread is looked at). All on one processor. 1. The hidden page's threads have a lower priority, the front one's the usual. 2. Control+Tab changes that over. 3. Two tabs that share a process both have
the usual one while either is in front. 4. The time of a letter with the busy tab is at most MOST (1.35) times the one without it; without giving way it's about twice, and three times with the worker too.
5. A hidden page that plays sound keeps the usual one until
the sound has ended. (It's far too soft to hear.) 6. A Browser that couldn't raise a priority again (RLIMIT_NICE as it is without the package's limits.d file) lowers none."""
import ctypes, http.server, os, resource, shutil, struct, subprocess, sys, tempfile, threading, time
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); B = os.environ.get("BROWSER"); MOST = float(os.environ.get("MOST", 1.35)); LONG = float(os.environ.get("LONG", 1))
if not os.environ.get("WAY_TEST"):   # the limit first, as a login with the package's file would give it: only root may
    me = ["env", "WAY_TEST=1", sys.executable, *sys.argv]; me = me if B else ["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", *me]
    if resource.getrlimit(resource.RLIMIT_NICE)[1] in range(20) and subprocess.run([*([] if os.getuid() == 0 else ["sudo", "-n"]), "prlimit", f"--pid={os.getpid()}", "--nice=20:20"]).returncode: print("can't set the limit"); sys.exit(2)
    sys.exit(subprocess.run(me).returncode)
os.setpriority(os.PRIO_PROCESS, 0, 0)      # (run.sh starts its tests at nice 19: with that every page would be lowered from the start)
T = tempfile.mkdtemp(prefix="way-", dir=os.environ.get("TMPDIR", "/var/tmp")); H = T + "/home"; os.makedirs(H); said = {}; bad = 0
FRONT = """<!DOCTYPE html><title>front</title><body><p id=p contenteditable>letters </p><div id=l></div><script>
for (let i = 0; i < 400; i++) document.getElementById("l").append(Object.assign(document.createElement("span"), { textContent: "word" + i + " " }));
let took = [], n = +location.search.slice(1); const p = document.getElementById("p"), work = k => { while (k-- > 0) { p.append("a"); p.firstChild.remove(); p.offsetHeight; } };   // (always 50 letters: each step costs the same)
p.textContent = ""; for (let i = 0; i < 50; i++) p.append("a");
if (!n) { for (const long of [3000, 2000]) { const t = performance.now(); let k = 0, now; do { work(20); k += 20; } while ((now = performance.now()) - t < long); n = Math.ceil(k * 100 / (now - t)); } fetch("/say?n=" + n); }
setInterval(() => { const t = performance.now(); work(n); const c = new MessageChannel;
 c.port1.onmessage = () => { took.push(performance.now() - t); if (took.length == 15) { const s = took.sort((a, b) => a - b); fetch("/say?letter=" + s[7].toFixed(2)); took = []; } }; c.port2.postMessage(0); }, 200);
</script>"""
BUSY = """<!DOCTYPE html><title>busy</title><body>busy<script>
if (location.search != "?alone") { const w = new Worker(URL.createObjectURL(new Blob(["for (let i = 0;; i++) if (i % 1e7 == 0) postMessage(i)"]))); w.onmessage = () => {}; } const c = new MessageChannel; c.port1.onmessage = () => { const e = performance.now() + 50; while (performance.now() < e); c.port2.postMessage(0); }; c.port2.postMessage(0); fetch("/say?busy=1");
</script>"""
OPENER = """<!DOCTYPE html><title>opener</title><body style="margin:0"><button style="position:fixed;inset:0;width:100%;height:100%" onclick="window.open('/opened')">open</button><script>fetch("/say?opener=1")</script>"""

SOUND = """<!DOCTYPE html><title>sound</title><body style="margin:0"><button style="position:fixed;inset:0;width:100%;height:100%">play</button><script>
const a = new Audio("/wav"); a.onplaying = () => fetch("/say?plays=1"); a.onended = () => fetch("/say?ended=1"); a.onerror = () => fetch("/say?plays=0"); document.querySelector("button").onclick = () => a.play(); fetch("/say?sound=1")</script>"""


def wav(): n = int(8000 * 12 * LONG); return b"RIFF" + struct.pack("<I4s4sIHHIIHH4sI", 36 + 2 * n, b"WAVE", b"fmt ", 16, 1, 1, 8000, 16000, 2, 16, b"data", 2 * n) + struct.pack("<2h", 1, -1) * (n // 2)


class Pages(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass

    def do_GET(s):
        path, _, q = s.path.partition("?")
        if path == "/say": k, v = q.split("="); said.setdefault(k, []).append(float(v))
        d = {"/front": FRONT, "/busy": BUSY, "/opener": OPENER, "/sound": SOUND, "/opened": "<!DOCTYPE html><title>opened</title><script>fetch('/say?opened=1')</script>"}.get(path, "").encode() if path != "/wav" else wav()
        s.send_response(200); s.send_header("Content-Type", "audio/wav" if path == "/wav" else "text/html"); s.send_header("Content-Length", str(len(d))); s.end_headers(); s.wfile.write(d)


def ok(good, what):
    global bad
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good


def until(what, seconds=40):
    end = time.time() + seconds * LONG
    while time.time() < end:
        if what(): return True
        time.sleep(.1)
    return False


def pages():   # {process: the priorities of its threads}; with a WebKit newer than ours of its first thread alone, for the others may have the usual one again (giveway.h)
    r = {}
    for q in filter(str.isdigit, os.listdir("/proc")):
        try:
            if b"WebKitWebProcess" not in open(f"/proc/{q}/cmdline", "rb").read() or f"G4_WAY_TEST={T}".encode() not in open(f"/proc/{q}/environ", "rb").read(): continue
            if open(f"/proc/{q}/comm").read().strip() == "bwrap": continue
            r[int(q)] = sorted({int(open(f"/proc/{q}/task/{t}/stat").read().rpartition(")")[2].split()[16]) for t in ([q] if newer else os.listdir(f"/proc/{q}/task"))})
        except OSError: pass
    return r


class Hands:   # XTEST by itself, or the program that HANDS names: the one that browser-click-order.py takes, and it has to let Control+Tab through
    p = None

    def __init__(s):
        if os.environ.get("HANDS"): s.p = subprocess.Popen([os.environ["HANDS"], os.environ.get("G4KIT", "")], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1); s.heard(); return
        s.x, s.t = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6"); s.x.XOpenDisplay.restype = ctypes.c_void_p; s.x.XStringToKeysym.restype = ctypes.c_ulong; s.d = ctypes.c_void_p(s.x.XOpenDisplay(None))

    def heard(s):
        l = s.p.stdout.readline().strip()
        if not l.startswith("ok"): print("   " + (l or "STOPPED: no hands"), flush=True); p.kill(); shutil.rmtree(T, ignore_errors=True); os._exit(3)
        return l[3:]

    def do(s, line):
        if s.p: s.p.stdin.write(line + "\n"); return s.heard()
        what, *a = line.split(); now = ctypes.c_ulong(0)
        if what == "window": return f"0 0 {s.x.XDisplayWidth(s.d, 0)} {s.x.XDisplayHeight(s.d, 0)}"
        if what == "move": s.t.XTestFakeMotionEvent(s.d, -1, int(a[0]), int(a[1]), now)
        elif what in ("press", "release"): s.t.XTestFakeButtonEvent(s.d, int(a[0]), what == "press", now)
        else: s.t.XTestFakeKeyEvent(s.d, s.x.XKeysymToKeycode(s.d, ctypes.c_ulong(s.x.XStringToKeysym(a[0].encode()))), what == "down", now)
        s.x.XSync(s.d, 0)


def by_hand(*lines):
    global sent
    h = Hands()
    for l in lines:
        if callable(l): l(); continue
        if l == "middle": x, y, w, k = map(int, h.do("window").split()); l = f"move {x + w // 2} {y + k // 2}"
        time.sleep(.05); sent = time.time(); h.do(l)
    if h.p: h.p.stdin.close(); h.p.wait()


def back():   # how long the page that comes to the front was still lowered after the last key
    global raised
    while low and os.getpriority(os.PRIO_PROCESS, low[0]) and time.time() - sent < 15: time.sleep(.005)
    raised = (time.time() - sent) * 1000


def start(*paths):
    global p
    said.clear(); one = min(os.sched_getaffinity(0))
    p = subprocess.Popen([B, *(f"http://127.0.0.1:{server.server_port}/{n}" for n in paths)], env=dict(env, G4_WAY_TEST=T), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, preexec_fn=lambda: os.sched_setaffinity(0, {one}))


def end(): p.terminate(); until(lambda: p.poll() is not None, 10); p.kill(); until(lambda: not pages(), 10)
def letter(): said["letter"] = []; until(lambda: len(said["letter"]) > 2, 90); return min(said["letter"][1:] or [0])


try:
    if not B:
        B = T + "/g4-browser"; ask = lambda *m: subprocess.run(["pkg-config", "--cflags", "--libs", *m], capture_output=True, text=True, check=True).stdout.split(); flags = ask("webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0", "x11")
        os.mkdir(T + "/part"); subprocess.run(["gcc", "-O1", "-w", "-shared", "-fPIC", "-o", T + "/part/g4-page.so", f"{ROOT}/browser/page-part.c", *flags], check=True)
        subprocess.run(["gcc", "-O1", "-w", f'-DPAGE_PART="{T}/part"', f"-I{ROOT}/browser", "-o", B, f"{ROOT}/browser/g4-browser.c", f"{ROOT}/browser/reader.c", *flags, "-lm"], check=True)
    newer = ctypes.CDLL("libwebkit2gtk-4.1.so.0").webkit_get_minor_version() > 52; second = "busy?alone" if newer else "busy"
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); threading.Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ, HOME=H, XDG_CONFIG_HOME=H + "/.config", XDG_CACHE_HOME=H + "/.cache", XDG_DATA_HOME=H + "/.local/share")
    start("front"); ok(until(lambda: said.get("letter")), "the page came"); alone = letter(); front = "front?%d" % said["n"][0]; end()
    start(front, second); ok(until(lambda: said.get("busy") and said.get("letter"), 90), "both tabs came")
    ok(until(lambda: sorted(pages().values()) == [[0], [19]], 15), f"the page in front has the usual priority, every thread of the hidden one a lower one: {pages()}")
    both = letter(); low = [q for q, n in pages().items() if n == [19]]; by_hand("down Control_L", "down Tab", back, "up Tab", "up Control_L")
    print(f"   (the usual priority was there {raised:.0f} ms after Tab went down)")
    ok(until(lambda: sorted(pages().values()) == [[0], [19]] and [q for q, n in pages().items() if n == [0]] == low, 15), f"Control+Tab changes that over: {pages()}"); end()
    ok(60 < alone < 200, f"a letter by itself takes about as long as meant, 100 ms: {alone:.1f} ms"); ok(alone and both < alone * MOST, f"a letter: {alone:.1f} ms alone, {both:.1f} ms with a busy tab behind ({both / max(alone, .01):.1f} times; {MOST} at most)")
    start("opener"); until(lambda: said.get("opener")); time.sleep(1.5 * LONG); by_hand("middle", "press 1", "release 1"); shown = until(lambda: said.get("opened"), 20); time.sleep(2 * LONG)
    ok(shown and list(pages().values()) == [[0]], f"a tab and the one it opened share a process: it has the usual priority: {pages()}"); end()
    start("sound", "front"); until(lambda: said.get("sound") and said.get("letter"), 90); by_hand("middle", "press 1", "release 1"); plays = until(lambda: said.get("plays"), 20) and said["plays"][0]; time.sleep(1.5 * LONG)
    by_hand("down Control_L", "down Tab", "up Tab", "up Control_L"); time.sleep(4 * LONG); during = pages(); still = not said.get("ended"); ok(plays and still and sorted(during.values()) == [[0], [0]], f"a hidden page that plays sound isn't lowered: {during}")
    until(lambda: said.get("ended"), 30); ok(until(lambda: sorted(pages().values()) == [[0], [19]], 15), f"it is once the sound has ended: {pages()}"); end()
    subprocess.run(["prlimit", f"--pid={os.getpid()}", "--nice=0:0"], check=True); start(front, second); until(lambda: said.get("busy") and said.get("letter"), 90); time.sleep(3 * LONG)
    ok(sorted(pages().values()) == [[0], [0]], f"without the right to raise it again, none is lowered: {pages()}"); without = letter(); end()
    print(f"   (a letter with a busy tab that doesn't give way: {without:.1f} ms)")
finally:
    try: p.kill()
    except NameError: pass
    shutil.rmtree(T, ignore_errors=True)
print("ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad))
