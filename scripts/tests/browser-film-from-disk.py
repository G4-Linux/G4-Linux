#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A page on the disk plays the film beside it, as a page does that was saved with its film; a page from the web gets at no film on the disk (our engine's patch 0309).

  BROWSER=PATH browser-film-from-disk.py   with a G4's own Browser and engine, on the X server and the message bus there are
  LONG=3      for a slow computer: all waits this many times as long
  ONLY=web or ONLY=disk: only the one half

web   a page from this program asks for a film on the disk by its address and by a server's redirect: an error each time, and nobody has opened the file. The same film over the network plays.
disk  page and film are in one folder of a home folder: the film plays, jumps forward and back, goes round twice and ends. Three small films (those of browser-film-loops.py), one of 3 MB whose index comes last, and a sound of 5 MB.
      A film that isn't there is an error, and what's drawn from a film can't be read by the page's script. And the page's own process hasn't had a film open: in WebKit's sandbox it couldn't."""
import ast, ctypes, http.server, json, os, shutil, struct, subprocess, sys, tempfile, threading, time, zlib, base64
B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1)); T = tempfile.mkdtemp(prefix="film-disk-", dir=os.environ.get("TMPDIR", "/var/tmp")); go = 0; state = {}; bad = looked = 0; holders = {}
if not B: print("left out: it needs BROWSER=PATH with our engine"); raise SystemExit(77)
loops = ast.parse(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "browser-film-loops.py")).read())
FILMS = eval(compile(ast.Expression(next(n.value.body for n in loops.body if isinstance(n, ast.Assign) and n.targets[0].id == "FILMS")), "films", "eval"))


def box(kind, data): return struct.pack(">I4s", 8 + len(data), kind) + data
def boxes(data):
    at = 0
    while at < len(data): size, kind = struct.unpack(">I4s", data[at:at + 8]); yield kind, data[at + 8:at + size]; at += size


def moved(data, by, inside=(b"moov", b"trak", b"mdia", b"minf", b"stbl")):
    "the index with every place in the file moved by so many bytes"
    out = b""
    for kind, d in boxes(data):
        if kind in inside: d = moved(d, by)
        elif kind == b"stco": n = struct.unpack(">I", d[4:8])[0]; d = d[:8] + struct.pack(f">{n}I", *(v + by for v in struct.unpack(f">{n}I", d[8:8 + 4 * n])))
        out += box(kind, d)
    return out


film = FILMS["silent.mp4"]; parts = dict(boxes(film)); was = film.index(b"mdat") + 4; start = box(b"ftyp", parts[b"ftyp"]) + box(b"free", bytes(3 << 20))
FILMS["index-last.mp4"] = start + box(b"mdat", parts[b"mdat"]) + moved(box(b"moov", parts[b"moov"]), len(start) + 8 - was)
RATE = 44100; wave = b"".join(struct.pack("<hh", v, v) for v in ((i % 100 - 50) * 60 for i in range(RATE))) * 30
FILMS["sound.wav"] = b"RIFF" + struct.pack("<I4s4sIHHIIHH4sI", 36 + len(wave), b"WAVE", b"fmt ", 16, 1, 2, RATE, 4 * RATE, 4, 16, b"data", len(wave)) + wave
for name, data in FILMS.items(): open(f"{T}/{name}", "wb").write(data)
SECRET = T + "/on-the-disk.mp4"; shutil.copy(T + "/silent.mp4", SECRET)
# page: from where, the film's address in it, what's to come
CASES = [("web", "/silent.mp4", "plays"), ("web", f"file://{SECRET}", "error"), ("web", "/away.mp4", "error")] + [("disk", f, "plays") for f in FILMS] + [("disk", "none.mp4", "error")]
PAGE = """<!DOCTYPE html><title>film</title><video id="film" width="320" height="180" src="%s"></video><script>
const film = document.getElementById("film"), here = %d, sound = film.src.endsWith(".wav"), steps = []; let picture = -1, rounds = 0, last = 0, done = false, clicked = false;
const each = (now, p) => { picture = p.mediaTime; film.requestVideoFrameCallback(each); }; film.requestVideoFrameCallback(each); const at = () => sound ? film.currentTime : picture;
setInterval(() => { const t = film.currentTime; if (t < last - 1) rounds++; last = t; }, 40); addEventListener("click", () => { clicked = true; film.play().catch(() => 0); }, { once: true });
const until = async (name, what, seconds) => { const begun = performance.now(); while (!what()) { if (film.error) throw "error " + film.error.code; if (performance.now() - begun > seconds * 1000 * %g) throw name + ": waited in vain at " + film.currentTime + ", picture " + picture; await new Promise((r) => setTimeout(r, 30)); } steps.push(name + " " + Math.round(performance.now() - begun) + " ms"); };
const jump = async (name, to) => { let there = false; film.addEventListener("seeked", () => { there = true; }, { once: true }); film.currentTime = to; await until(name, () => there && film.currentTime > to + .2 && film.currentTime < to + 1.5 * %g && at() > to - .2 && at() < to + 1.5 * %g, 40); };
(async () => { try {
    await until("there", () => film.readyState >= 3, %d); await until("clicked", () => clicked, 60); await until("plays", () => film.currentTime > .7 && at() > .5, 40); const long = film.duration;
    await jump("forward", long * .6); await jump("back", long * .1); if (sound) await jump("far", long - 5);
    film.loop = true; if (!sound) { rounds = 0; await until("twice round", () => rounds >= 2, 60); } film.loop = false; await until("the end", () => film.ended && film.currentTime > long - .4, 60);
    if (!sound) { let read = "yes"; const c = document.createElement("canvas").getContext("2d"); c.drawImage(film, 0, 0); try { c.getImageData(0, 0, 1, 1); } catch (e) { read = e.name; } steps.push("read by the script: " + read); }
} catch (e) { steps.push("" + e); } done = true; })();
setInterval(async () => { const next = await (await fetch("%s/talk", { method: "POST", body: JSON.stringify({ here, done, clicked, steps, wide: film.videoWidth, error: film.error ? film.error.code : 0, ready: film.readyState }) })).json(); if (next !== here) location.replace(location.protocol === "file:" ? "page" + next + ".html" : "/?" + next); }, 250);
</script>"""
def page(k): return PAGE % (CASES[k][1], k, LONG, LONG, LONG, 60 if CASES[k][2] == "plays" else 12, f"http://127.0.0.1:{server.server_port}")


class Pages(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(s, *a): pass

    def send(s, kind, data, code=200, *more):
        s.send_response(code); s.send_header("Content-Type", kind); s.send_header("Content-Length", str(len(data))); s.send_header("Access-Control-Allow-Origin", "*"); [s.send_header(*m) for m in more]; s.end_headers(); s.wfile.write(data)

    def do_GET(s):
        name = s.path[1:].split("?")[0]; part = s.headers.get("Range", ""); asked.append(name)
        if not name: s.send("text/html; charset=utf-8", page(int(s.path.partition("?")[2] or 0)).encode()); return
        if name == "away.mp4": s.send("text/plain", b"", 302, ("Location", f"file://{SECRET}")); return
        data = FILMS.get(name)
        if data is None: s.send("text/plain", b"no", 404)
        elif part.startswith("bytes="): a, _, b = part[6:].partition("-"); a, b = int(a or 0), min(int(b or len(data)), len(data) - 1); s.send("video/mp4", data[a:b + 1], 206, ("Content-Range", f"bytes {a}-{b}/{len(data)}"), ("Accept-Ranges", "bytes"))
        else: s.send("video/mp4", data, 200, ("Accept-Ranges", "bytes"))

    def do_POST(s):
        o = json.loads(s.rfile.read(int(s.headers["Content-Length"])))
        if o["here"] == go: state.update(o)
        s.send("application/json", json.dumps(go).encode())


def look():
    "who has a film open: WebKit's processes are looked for once a second, their files ten times, as a slow Mac has only one processor"
    known, then = {}, 0
    while True:
        if time.time() > then + 1:
            known = {}; then = time.time()
            for pid in filter(str.isdigit, os.listdir("/proc")):
                try: said = open(f"/proc/{pid}/cmdline", "rb").read()
                except OSError: continue
                known.update({pid: w for w in ("WebKitWebProcess", "WebKitNetworkProcess") if w.encode() in said})
        for pid, who in known.items():
            try: names = [os.path.basename(os.readlink(f"/proc/{pid}/fd/{f}")) for f in os.listdir(f"/proc/{pid}/fd")]
            except OSError: continue
            for name in names:
                if name in FILMS: holders.setdefault(name, set()).add(who)
        time.sleep(.1)


def until(what, seconds):
    end = time.time() + seconds * LONG
    while time.time() < end and p.poll() is None:
        if what(): return True
        time.sleep(.05)
    return False


asked = []; server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); server.daemon_threads = True; server.handle_error = lambda *a: None; threading.Thread(target=server.serve_forever, daemon=True).start(); threading.Thread(target=look, daemon=True).start()
env = dict(os.environ, HOME=T, XDG_CONFIG_HOME=T + "/.config", XDG_CACHE_HOME=T + "/.cache", XDG_DATA_HOME=T + "/.local/share")
x, X = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6"); x.XOpenDisplay.restype = ctypes.c_void_p; d = ctypes.c_void_p(x.XOpenDisplay(None)); now = ctypes.c_ulong(0)
C = ctypes.CDLL(None, use_errno=True); note = C.inotify_init1(os.O_NONBLOCK); assert C.inotify_add_watch(note, SECRET.encode(), 0x20) >= 0   # IN_OPEN
def opened():
    try: return len(os.read(note, 4096)) // 16
    except BlockingIOError: return 0


open(SECRET).close(); assert opened() == 1   # so it does notice
for k in range(len(CASES)): open(f"{T}/page{k}.html", "w").write(page(k))
for way in ("web", "disk"):   # a page from the web can't go on to one from the disk: a Browser for each
    mine = [k for k, c in enumerate(CASES) if c[0] == way and os.environ.get("ONLY", way) == way]
    if not mine: continue
    state.clear(); go = mine[0]; p = subprocess.Popen([B, f"file://{T}/page{go}.html" if way == "disk" else f"http://127.0.0.1:{server.server_port}/"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for k in mine:
            name, how = CASES[k][1:]; state.clear(); go = k; asked.clear(); until(lambda: state.get("ready", 0) >= 3 or state.get("done"), 70)
            if not state.get("done"): time.sleep(LONG); X.XTestFakeMotionEvent(d, -1, x.XDisplayWidth(d, 0) // 2, x.XDisplayHeight(d, 0) * 2 // 3, now); X.XTestFakeButtonEvent(d, 1, 1, now); X.XTestFakeButtonEvent(d, 1, 0, now); x.XSync(d, 0)
            until(lambda: state.get("done"), 300); s = dict(state); steps = s.get("steps", []); n = opened(); short = name.replace(f"file://{T}", "file://…")
            if how == "error": good = s.get("done") and s.get("error") == 4 and not s.get("wide") and s.get("ready", 0) < 2 and not n and (name[1:] in asked or name[0] != "/")
            else: good = s.get("done") and not s.get("error") and any(t.startswith("the end") for t in steps) and (way == "web" or "read by the script: yes" not in steps and "WebKitWebProcess" not in holders.get(name, ()))
            bad += not good; looked += 1; print(("   ok: " if good else "   BAD: ") + f"from the {way}, {short}: " + (f"error {s.get('error')}, state {s.get('ready')}, {s.get('wide')} dots wide, the file on the disk opened {n} times" if how == "error" else ", ".join(steps) + ("; " + (" and ".join(sorted(holders[name])) + " had it open" if name in holders else "nobody was seen with it open") if way == "disk" else "")), flush=True)
    finally:
        p.terminate()
        try: p.wait(20 * LONG)
        except subprocess.TimeoutExpired: p.kill()
shutil.rmtree(T, ignore_errors=True); print("NOTHING TESTED: no case has that name" if not looked else "ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad) if looked else 2)
