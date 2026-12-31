#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What comes in many small pieces costs the same from beginning to end, and the bytes are right whatever happens meanwhile (our engine's patch 0316).

  BROWSER=PATH browser-long-load.py      with a G4's own Browser and engine, on the X server there is; about a minute on a G4
  LONG=3       for a slow computer: most waits this many times as long

The Browser's network process keeps a list of a file's pieces until all are there, for its store on the disk. 8 MB come here in 8,000 pieces, 400 a second. How often the list was moved to a larger place is counted, with a library of a few lines
before the C library's malloc: lists of 256 pieces and more that asked for a size never asked for before. Without 0316 that's once for each piece. (Without a C compiler this isn't counted.) How long the process worked for each quarter is only said.
Then the bytes, each time by their SHA-256: the middle of the file while it's loading, two readers of one load, a load the page breaks off, one the server breaks off, from the disk, from the disk after the Browser was closed and opened again, and a
jump in a film to a place that hasn't come yet."""
import base64, hashlib, http.server, mmap, os, re, shutil, socket, struct, subprocess, sys, tempfile, threading, time, zlib
B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1)); SIZE = 1024; bad = 0; said = {}; asked = {}; worked = []; quarter = threading.Event(); half = threading.Event(); torn = []; jumps = []
if not B: print("left out: it needs BROWSER=PATH with our engine"); raise SystemExit(77)
bytes_of = lambda name, pieces: b"".join(hashlib.sha256(name.encode() + struct.pack(">I", n)).digest() for n in range(pieces * SIZE // 32))
FILES = {n: bytes_of(n, k) for n, k in (("long", 8000), ("two", 1500), ("left", 1500), ("torn", 1500))}; right = lambda data: f"{len(data)}-{hashlib.sha256(data).hexdigest()}"; MIDDLE = (6000000, 6099999)
FILES["film"] = zlib.decompress(base64.b85decode(re.search(r'^FILM = "(.*)"$', open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "browser-film-clock.py")).read(), re.M)[1]))   # 20 seconds, ten pictures a second, each with its number
COUNT = r"""
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
extern void *__libc_malloc(size_t);
static volatile unsigned *seen;   /* how many sizes; then a bit for each */
__attribute__((constructor)) static void begin(void) {
    char line[4096]; int f = open("/proc/self/cmdline", O_RDONLY), n = f < 0 ? 0 : read(f, line, sizeof line - 1); if (f >= 0) close(f);
    if (n <= 0) return;
    line[n] = 0; for (int i = 0; i < n; i++) if (!line[i]) line[i] = ' ';
    if (!strstr(line, "WebKitNetworkProcess") || !getenv("COUNT_IN")) return;
    f = open(getenv("COUNT_IN"), O_RDWR); if (f < 0) return;
    void *p = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0); close(f); if (p != MAP_FAILED) seen = p;
}
void *malloc(size_t n) {
    if (seen && n >= 256 * 2 * sizeof(size_t) && n < 131072) { unsigned b = n / 8; if (!(seen[1 + b / 32] >> b % 32 & 1)) { seen[1 + b / 32] |= 1u << b % 32; seen[0]++; } }
    return __libc_malloc(n);
}
"""
PAGE = """<!DOCTYPE html><title>file</title><p>A long file.</p><canvas id="c" width="320" height="180"></canvas><video id="film" muted></video><script>
const say = (what, value) => fetch("/said?" + what + "=" + value), film = document.getElementById("film"), context = document.getElementById("c").getContext("2d");
const sum = async (all) => all.byteLength + "-" + Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256", all)), (b) => b.toString(16).padStart(2, "0")).join(""), get = async (name, how) => sum(await (await fetch("/" + name + ".bin", how)).arrayBuffer());
const number = () => { context.drawImage(film, 0, 0, 320, 180); const at = (k) => context.getImageData(8 + 16 * k, 8, 1, 1).data[1] > 128; let n = 0; for (let k = 0; k < 8; k++) n += at(k + 1) << k; return at(0) ? n : -1; };
const steps = {
    first: async () => { const all = get("long"); await fetch("/quarter"); say("middle", await get("long", { headers: { Range: "bytes=%d-%d" }, cache: "no-store" })); return all; },
    disk: () => get("long"),
    two: async () => { const [a, b] = await Promise.all([fetch("/two.bin"), fetch("/two.bin")]), c = a.clone(); return (await Promise.all([a, b, c].map(async (r) => sum(await r.arrayBuffer())))).join(); },
    left: async () => { const stop = new AbortController(), load = get("left", { signal: stop.signal }).catch((e) => e.name); await fetch("/half"); stop.abort(); return await load + "," + await get("left"); },
    torn: async () => await get("torn").catch((e) => e.name) + "," + await get("torn"),
    jump: () => new Promise((done) => { film.onerror = () => done("error"); film.onloadedmetadata = () => { film.onseeked = () => setTimeout(() => done(film.currentTime + "-" + number()), 300); film.currentTime = 15.05; }; film.src = "film.mp4"; }),
};
(async () => { await say("here", 1); for (const step of "%s".split(" ")) try { await say(step, await steps[step]()); } catch (e) { await say(step, "wrong:" + e); } })();
</script>"""


def network():   # how long the Browser's network process has worked, in seconds
    ticks = 0
    for q in filter(str.isdigit, os.listdir("/proc")):
        try:
            if b"WebKitNetworkProcess" in open(f"/proc/{q}/cmdline", "rb").read() and T.encode() in open(f"/proc/{q}/environ", "rb").read(): ticks += sum(map(int, open(f"/proc/{q}/stat").read().rsplit(")", 1)[1].split()[11:13]))
        except OSError: pass
    return ticks / os.sysconf("SC_CLK_TCK")


class Pages(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(s, *a): pass

    def do_GET(s):
        name = s.path[1:].split("?")[0].split(".")[0]; data, kind, code, part = b"", "text/plain", 200, None
        if name == "said": what, value = s.path[6:].split("=", 1); said[what] = value
        elif name in ("quarter", "half"): (quarter if name == "quarter" else half).wait(60 * LONG)
        elif name in FILES:
            data = whole = FILES[name]; kind = "video/mp4" if name == "film" else "application/octet-stream"; part = re.match(r"bytes=(\d+)-(\d*)", s.headers.get("Range") or "")
            if part: a, b = int(part[1]), min(int(part[2] or len(whole) - 1), len(whole) - 1); data = whole[a:b + 1]; code = 206
            else: asked[name] = asked.get(name, 0) + 1
        elif s.path == "/": data, kind = PAGE.encode(), "text/html; charset=utf-8"
        s.send_response(code); s.send_header("Content-Type", kind); s.send_header("Content-Length", str(len(data))); s.send_header("Accept-Ranges", "bytes"); s.send_header("Cache-Control", "max-age=3600" if name in FILES else "no-store"); part and s.send_header("Content-Range", f"bytes {a}-{b}/{len(whole)}"); s.end_headers()
        s.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1); begin = time.time()
        try:
            if name == "film" and (not part or a == 0):   # its head at once, the rest within some 20 seconds
                s.wfile.write(data[:2500])
                for n in range(2500, len(data), 31): s.wfile.write(data[n:n + 31]); s.wfile.flush(); time.sleep(.1 * LONG)
            elif name == "film": jumps.append(a); s.wfile.write(data)
            elif name in FILES and not part:
                name == "long" and worked.append(network())
                for n in range(len(data) // SIZE):
                    s.wfile.write(data[n * SIZE:(n + 1) * SIZE]); s.wfile.flush(); time.sleep(max(0, begin + (n + 1) * LONG / 400 - time.time()))
                    if name == "long" and (n + 1) % 2000 == 0: worked.append(network()); quarter.set()
                    if name == "left" and n == 750: half.set()
                    if name == "torn" and n == 750 and asked[name] == 1: torn.append(1); s.close_connection = True; s.connection.shutdown(socket.SHUT_RDWR); return
            else: s.wfile.write(data)
        except OSError: s.close_connection = True


def ok(good, what):
    global bad
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; return good


def until(what, seconds):
    end = time.time() + seconds * LONG
    while time.time() < end and p.poll() is None:
        if what in said: return True
        time.sleep(.2)
    return False


def browser():
    env = dict(os.environ, HOME=T, XDG_CONFIG_HOME=T + "/c", XDG_CACHE_HOME=T + "/k", XDG_DATA_HOME=T + "/d")
    if counted: env.update(COUNT_IN=T + "/count", LD_PRELOAD=" ".join(filter(None, [T + "/count.so", os.environ.get("LD_PRELOAD")])))
    return subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/"], env=env, stdout=subprocess.DEVNULL, stderr=open(os.environ.get("ERRTO", "/dev/null"), "a"))


def close():
    p.poll() is None and p.terminate()
    try: p.wait(15 * LONG)
    except subprocess.TimeoutExpired: p.kill(); p.wait()


ORDER = PAGE; PAGE = ORDER % (*MIDDLE, "first two left torn jump disk"); LONG_ONE, short = right(FILES["long"]), lambda s: s if len(s) < 120 else s[:120] + "..."
T = tempfile.mkdtemp(prefix="longload-", dir=os.environ.get("TMPDIR", "/var/tmp")); server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start()
open(T + "/count.c", "w").write(COUNT); open(T + "/count", "wb").write(bytes(8192)); cc = shutil.which("cc") or shutil.which("gcc"); counted = bool(cc) and subprocess.run([cc, "-O1", "-shared", "-fPIC", "-o", T + "/count.so", T + "/count.c"]).returncode == 0
p = browser()
try:
    if not ok(until("here", 60), "the page is there"): raise SystemExit(1)
    if not ok(until("first", 90) and said["first"] == LONG_ONE, "8 MB in 8,000 pieces come out right" + ("" if said.get("first") == LONG_ONE else ": " + short(str(said)))): raise SystemExit(1)
    if counted: moves = struct.unpack("=I", open(T + "/count", "rb").read(4))[0]; ok(0 < moves < 200, f"the list of the pieces was moved to a larger place at most {moves} times (wanted: 1 to 199, and not once for each piece)")
    else: print("   left out: how often the list was moved, there is no C compiler", flush=True)
    print("   the network process worked " + ", ".join(f"{b - a:.2f}" for a, b in zip(worked, worked[1:])) + " s for the four quarters", flush=True)
    ok(said.get("middle") == right(FILES["long"][MIDDLE[0]:MIDDLE[1] + 1]), "its middle, asked for after a quarter had come, is right")
    ok(until("two", 40) and said["two"] == ",".join([right(FILES["two"])] * 3), f"two loads at once of one file, one of them with two readers: right, the server was asked {asked.get('two')} time(s)")
    ok(until("left", 60) and said["left"] == "AbortError," + right(FILES["left"]), "broken off by the page half way, then loaded again: " + short(said.get("left", "nothing")))
    ok(until("torn", 60) and re.fullmatch(r"\w*Error," + right(FILES["torn"]), said["torn"]) and len(torn) == 1, "broken off by the server half way: an error and no half file, and right the second time: " + short(said.get("torn", "nothing")))
    ok(until("jump", 60) and said["jump"] in ("15.05-150", "15.05-151"), f"a jump in a film to 15.05 s while it's loading: second and picture {said.get('jump')}, asked for from byte {jumps}")
    ok(until("disk", 40) and said["disk"] == LONG_ONE and asked["long"] == 1, f"the long file from the disk: right, the server was asked {asked.get('long')} time(s)")
    time.sleep(2 * LONG); close(); said.clear(); PAGE = ORDER % (*MIDDLE, "disk"); before = asked["long"]; p = browser()
    ok(until("disk", 90) and said["disk"] == LONG_ONE and asked["long"] == before, "and after the Browser was closed and opened again: right, and the server wasn't asked" if said.get("disk") == LONG_ONE and asked["long"] == before else f"after the Browser was opened again: {short(str(said))}, asked {asked['long'] - before} time(s) more")
    ok(p.poll() is None, "the Browser is still there")
finally:
    close(); shutil.rmtree(T, ignore_errors=True)
print(f"{bad} BAD" if bad else "ALL PASSED"); sys.exit(1 if bad else 0)
