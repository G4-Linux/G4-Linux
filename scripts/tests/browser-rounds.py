#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What a page's process keeps when a frame with a big script loads itself again and again: the real Browser, one processor, the compiler on, and a site of the test's own
(rounds-script.py makes its scripts). A row per round: resident and private memory, address space, mappings, descriptors, threads, how full the pool for machine code is, and
the heap after its last full collection. At the end: the process must be the same one, and hold no more than it did after a quarter of the rounds. The first twenty rounds or so
fill the heap, the caches and the pool, and after them private memory goes up and down by 60 MB with the collections: so it takes 40 rounds or more, and compares the least of each quarter.

  browser-rounds.py [ROUNDS] [KIND...]      48 rounds unless told, some two minutes (under qemu 6 seconds a round with ROUNDS_TURNS=24); kinds, any of:
     same    the same script every time, not another one       page    the whole page loads itself, not the frame alone
     worker  the script runs in a worker too                   canvas  the frame draws, and reads its pictures back
     eval    pieces of it are made with new Function           leak    the page keeps 4 MB of every round: has to fail
     locks   the frame comes from another site and looks at navigator.locks, and the page has a service worker (browser-frame-locks.py)
     alone   with locks: no service worker, for comparison
  ROUNDS_G4=ROOT    the Browser and the engine that are installed in this root for a G4, under qemu, with the 2 GB of addresses that our kernel gives
  ROUNDS_OVER=FOLDER  with ROUNDS_G4: a package that was built but isn't installed there (its folder with usr/ in it), laid over the root for this test alone
  ROUNDS_HERE=1     on a G4 itself: the installed Browser, on the screen of the session it's started from, with an empty profile that goes again
  ROUNDS_BROWSER=FILE, ROUNDS_PART=FOLDER   with either: this Browser and this page's part instead of the installed ones
  ROUNDS_KEEP=FILE  the engine's log stays there; ROUNDS_TURNS=N: how long a script computes; ROUNDS_MOST=SECONDS; ROUNDS_REST=SECONDS before the last look; ROUNDS_CPU=N
"""
import http.server, importlib.util, os, re, shlex, shutil, signal, subprocess, sys, tempfile, threading, time, urllib.parse
sys.dont_write_bytecode = True
E = os.environ.get; G4 = E("ROUNDS_G4"); ON_G4 = E("ROUNDS_HERE") == "1"
if "ROUNDS" not in os.environ:     # (a bus of its own in any case: the Browser would give its page to one that's open already)
    cpu = [] if ON_G4 else ["taskset", "-c", E("ROUNDS_CPU") or str(max(os.sched_getaffinity(0)))]
    os.execvpe("dbus-run-session" if ON_G4 else "xvfb-run", ([] if ON_G4 else ["xvfb-run", "-a", "-s", "-screen 0 1024x768x24"]) + ["dbus-run-session", "--", *cpu, sys.executable, *sys.argv], dict(os.environ, ROUNDS="1"))
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.realpath(HERE + "/../.."); T = tempfile.mkdtemp(prefix=".rounds-", dir=E("ROUNDS_DIR") or os.path.expanduser("~")); H = T + "/home"
ROUNDS = next((int(a) for a in sys.argv[1:] if a.isdigit()), 48); KINDS = {a for a in sys.argv[1:] if not a.isdigit()}; TURNS = int(E("ROUNDS_TURNS") or 60); LOG = E("ROUNDS_KEEP") or T + "/log"
browser = None; rows = []; done = []; processes = []; over = threading.Event(); read = 0; bad = looked = 0; locks = set(); workers = 0
spec = importlib.util.spec_from_file_location("rounds_script", HERE + "/rounds-script.py"); maker = importlib.util.module_from_spec(spec); spec.loader.exec_module(maker)

START = "<!DOCTYPE html><title>Rounds</title><h1>Rounds</h1><script>var kept=[]</script><iframe src='/frame?n=%d' width=400 height=200></iframe>"
LOCKS = """<!DOCTYPE html><title>Rounds</title><h1>Rounds</h1><script>
function frame(){var f=document.createElement('iframe');f.width=400;f.height=200;f.src='http://127.0.0.1:'+location.port+'/frame?n=%d';document.body.appendChild(f)}
if(%d)frame();else navigator.serviceWorker.register('/worker.js').then(function(){return navigator.serviceWorker.ready}).then(function(r){setInterval(function(){r.active.postMessage('still there')},2000);frame()})
</script>"""
FRAME = """<!DOCTYPE html><title>frame</title><p id=p>computing<canvas id=c width=300 height=100></canvas><script>
var n=%d,kinds='%s',left=1;function has(k){return kinds.indexOf(k)>=0}function later(f){setTimeout(f,0)}
function done(x){if(--left)return;document.getElementById('p').firstChild.data='done '+x;fetch('/done?n='+n+'&x='+x).then(function(){
 if(has('page'))parent.location.replace('/start?n='+(n+1));else location.replace('/frame?n='+(n+1))})}
if(has('locks')){var l=String(navigator.locks);if(n%%2)navigator.locks.request('one',function(){});fetch('/locks?x='+encodeURIComponent(l))}
if(has('leak')){var a=new Uint8Array(4<<20);a.fill(n);parent.kept.push(a)}
if(has('canvas')){var g=document.getElementById('c').getContext('2d'),all=0;for(var i=0;i<20;i++){g.font=(8+i)+'px serif';g.fillStyle='#'+(100+i*37);g.fillText('Round '+n+' '+i,i*7,i*4+10);var d=g.getImageData(0,0,300,100).data;for(var k=0;k<d.length;k+=997)all+=d[k];all+=document.getElementById('c').toDataURL().length}}
if(has('eval')){for(var i=0,v=0;i<400;i++)v+=new Function('a','b','var t='+(n*1000+i)+';for(var k=0;k<200;k++)t=Math.imul(t^a,b+k)+'+i+'|0;return t')(i,n)}
if(has('worker')){left=2;fetch('/script?n='+n).then(function(r){return r.text()}).then(function(t){var u=URL.createObjectURL(new Blob(['function later(f){setTimeout(f,0)}function done(x){postMessage(x)}\\n'+t]));var w=new Worker(u);w.onmessage=function(e){w.terminate();URL.revokeObjectURL(u);done(e.data)}})}
</script><script src='/script?n=%d'></script>"""


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1


class Site(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def do_GET(s):
        global workers
        path, _, q = s.path.partition("?"); q = dict(urllib.parse.parse_qsl(q)); n = int(q.get("n", 0)); kind = "text/html"; body = ""
        if path == "/start": body = LOCKS % (n, "alone" in KINDS) if "locks" in KINDS else START % n
        elif path == "/worker.js": body = "addEventListener('message',function(){})"; kind = "text/javascript"; workers += 1
        elif path == "/locks": locks.add(q.get("x")); body = "yes"
        elif path == "/frame":
            try: look(n)
            except Exception as e: print("not measured:", repr(e), flush=True)
            if n >= ROUNDS: body = "<!DOCTYPE html><title>end</title>the end"; over.set()
            else: body = FRAME % (n, " ".join(sorted(KINDS)), n)
        elif path == "/script": body = maker.script(1 if "same" in KINDS else n + 1, turns=TURNS); kind = "text/javascript"
        elif path == "/done": done.append((n, q.get("x"))); body = "yes"
        body = body.encode(); s.send_response(200); s.send_header("Content-Type", kind); s.send_header("Cache-Control", "no-store"); s.send_header("Content-Length", str(len(body))); s.end_headers()
        try: s.wfile.write(body)
        except OSError: pass      # (the page's process has ended meanwhile)
    def handle(s):
        try: super().handle()
        except OSError: pass      # (the same, between two questions)
    def log_message(s, *a): pass


def ours(name):     # this test's processes of that program (under qemu they have another name)
    out = []
    for p in filter(str.isdigit, os.listdir("/proc")):
        try:
            if name in open(f"/proc/{p}/cmdline", "rb").read() and f"HOME={H}\0" in open(f"/proc/{p}/environ").read() and open(f"/proc/{p}/comm").read() != "bwrap\n": out.append(int(p))
        except OSError: pass
    return sorted(out)


def pages(): return ours(b"WebKitWebProcess\0")
def held(name):     # descriptors and resident MB of the window's or the network's process: when a receiver has no descriptor free, WebKit drops the connection, and the page's process goes with it
    p = ours(name)[-1:]; return (len(os.listdir(f"/proc/{p[0]}/fd")), int(re.search(r"VmRSS:\s+(\d+)", open(f"/proc/{p[0]}/status").read())[1]) // 1024) if p else (0, 0)


def look(n, what=""):
    global read
    for p in pages():
        try:
            status = dict(l.split(":", 1) for l in open(f"/proc/{p}/status")); smaps = open(f"/proc/{p}/smaps").read(); fds = len(os.listdir(f"/proc/{p}/fd"))
        except OSError: continue
        maps = [(int(a, 16), int(b, 16), r, dict((k, int(v)) for k, v in re.findall(r"(\w+): +(\d+) kB", rest))) for a, b, r, rest in re.findall(r"(?m)^(\w+)-(\w+) (\S+) (.*\n(?:[A-Z]\w+:.*\n)*)", smaps)]; mine = lambda: sum(m[3].get("Private_Dirty", 0) + m[3].get("Private_Clean", 0) for m in maps) / 1024; everything = mine()
        code = sum(m[3].get("Rss", 0) for m in maps if m[2].startswith("rwx")); more = ""
        if G4 or ON_G4: maps = [m for m in maps if m[0] < 1 << 31 and m[2][:3] != "---"]; more = f"   largest hole {max(b[0] - a[1] for a, b in zip(maps, maps[1:])) >> 20} MB"      # (the emulator has its own things above the 2 GB: they count in the resident memory only)
        with open(LOG, errors="replace") as f: f.seek(read); new = f.read(); read = f.tell()
        pool = [int(x) // 1024 for x in re.findall(r"executable memory with (\d+) bytes allocated", new)]; full = re.findall(r"FullCollection.*?=> (\d+)kb", new); every = len(re.findall(r"=> \d+kb", new))
        if G4 and not pool: code = rows[-1]["code"] if rows else 0
        row = dict(n=n, pid=p, heap=int(full[-1]) / 1024 if full else rows[-1]["heap"] if rows and rows[-1]["pid"] == p else None, private=mine(), size=sum(m[1] - m[0] for m in maps) / 1048576, fds=fds, threads=int(status["Threads"]), code=max(pool, default=code)); more += what; (row["window"], w), (row["network"], net) = held(b"/g4-browser\0"), held(b"WebKitNetworkProcess\0")
        if p not in processes:
            if processes: more += "   ANOTHER PROCESS"
            processes.append(p)
        if not rows:
            try: lib = re.search(r"/\S*/libwebkit2gtk-\S+", smaps)[0]; there = os.stat(f"/proc/{p}/root" + ("/usr/lib/" + os.path.basename(lib) if G4 else lib)); print(f"engine: {os.path.basename(lib)}, {there.st_size} bytes, of {time.strftime('%d %B %H:%M', time.localtime(there.st_mtime))}")
            except (OSError, TypeError) as e: print("engine: not known,", repr(e))
            print("round  process   resident  private  address  mappings  descriptors  threads  code KB   window, network: descriptors, MB   heap after a full collection, collections", flush=True)
        if G4: more += f"   the emulator's own {everything - row['private']:.0f} MB"
        if not what: rows.append(row)
        print(f"{n:5d}  {p:7d}  {int(status['VmRSS'].split()[0]) / 1024:7.1f}  {row['private']:7.1f}  {row['size']:8.0f}  {len(maps):7d}  {fds:7d}  {row['threads']:7d}    {row['code']:7d}   {row['window']:4d} {w:4d}, {row['network']:4d} {net:4d}   {full and '%.1f MB' % (int(full[-1]) / 1024) or '-'}, {len(full)} of {every}{more}", flush=True)


def checks(ended):
    if ended == "page": time.sleep(4)      # (the Browser writes its note a moment later)
    if "locks" in KINDS: ok(len(locks) == 1 and "LockManager" in str(*locks) and (workers > 0) == ("alone" not in KINDS), f"the frame has navigator.locks ({', '.join(map(str, locks))}), the page {'a' if workers else 'no'} service worker")
    whole = len({r["n"] for r in rows if r["pid"] == processes[0]}) - 1 if ended == "page" else len(done)      # (after its end the Browser opens the page again, and that goes on)
    ok(ended is None and whole == ROUNDS or ended == "time" and whole > 4, f"{whole} rounds of {ROUNDS} done" + (", the time was up" if ended == "time" else "")); notes = H + "/.local/share/g4-browser/page-ends.txt"
    ok(len(processes) == 1 and ended != "page", "one page's process from the first round to the last" if ended != "page" else f"the page's process has ended by itself, in round {whole}"); ok(not os.path.exists(notes), "the Browser has no note of a page's end" + ("\n" + open(notes).read() if os.path.exists(notes) else ""))
    mine = [r for r in rows if r["pid"] == processes[0]]; quarter = len(mine) // 4; early, late = mine[quarter:2 * quarter], mine[-quarter:]
    if ROUNDS < 40 or len(mine) < 40: print("   (too few rounds to say what grows: from 40)"); return
    # (on a 64-bit machine addresses are taken in large pieces, more or less of them from run to run, and say nothing)
    for k, name, room in (("heap", "the heap after a full collection, MB", 6), ("private", "private memory, MB", 30), *([("size", "address space, MB", 24)] if G4 or ON_G4 else []), ("fds", "descriptors", 3), ("threads", "threads", 4), ("window", "the window's descriptors", 4), ("network", "the network's descriptors", 4)):
        a, b = (min((r[k] for r in some if r[k] is not None), default=None) for some in (early, late))
        if a is None or b is None: print(f"   ({name}: not known in both quarters)")
        else: ok(b <= a + room, f"{name}: {a:.0f} at the least in the second quarter, {b:.0f} in the last")
    most = max(r["code"] for r in rows); ok(most < 32768, f"machine code: {most} KB at most, of 32768")


try:
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(3)); os.makedirs(H + "/.cache"); os.makedirs(H + "/.config"); os.makedirs(T + "/part"); open(LOG, "w").close(); program, part = E("ROUNDS_BROWSER") or "/usr/bin/g4-browser", E("ROUNDS_PART")
    if not G4 and not ON_G4:
        flags = lambda p: shlex.split(subprocess.run("pkg-config --cflags --libs " + p, shell=True, capture_output=True, text=True).stdout); program = T + "/g4-browser"
        subprocess.run(["cc", "-O1", "-w", "-shared", "-fPIC", "-D_GNU_SOURCE", f'-DPAGE_PART="{T}/part"', "-I", ROOT + "/browser", "-o", T + "/part/g4-page.so", ROOT + "/browser/page-part.c", *flags("webkit2gtk-web-extension-4.1")], check=True)
        subprocess.run(["cc", "-O1", "-std=gnu11", "-D_GNU_SOURCE", "-w", f'-DFILTERS="{T}/none"', f'-DPAGE_PART="{T}/part"', "-I", ROOT + "/browser", "-o", program, ROOT + "/browser/g4-browser.c", ROOT + "/browser/reader.c", *flags("webkit2gtk-4.1 libxml-2.0 libsoup-3.0"), "-lm"], check=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_") or (ON_G4 and k == "XDG_RUNTIME_DIR")}; env.update(HOME=H, NO_AT_BRIDGE="1", GSETTINGS_BACKEND="memory", JSC_logExecutableAllocation="true", JSC_logGC="1")
    if not G4 and not ON_G4: env.update(LC_ALL="C.UTF-8", JSC_useDFGJIT="false", JSC_useFTLJIT="false", JSC_jitMemoryReservationSize=str(32 << 20))      # (a G4 has the first compiler only, and a pool of 32 MB)
    http.server.ThreadingHTTPServer.daemon_threads = True; server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site); threading.Thread(target=server.serve_forever, daemon=True).start(); command = [program, f"http://{'localhost' if 'locks' in KINDS else '127.0.0.1'}:{server.server_port}/start"]
    if G4:
        env.update(LC_ALL="C", QEMU_CPU="7447a", QEMU_RESERVED_VA="0x80000000", PATH="/usr/bin:/bin"); own = lambda *paths: [w for p in paths for w in ("--ro-bind", *p)]; bus = os.environ["DBUS_SESSION_BUS_ADDRESS"].split("path=")[1].split(",")[0]; auth = E("XAUTHORITY")
        package = E("ROUNDS_OVER"); command = ["bwrap", "--ro-bind", G4, "/", *(["--overlay-src", G4 + "/usr", "--overlay-src", package + "/usr", "--ro-overlay", "/usr"] if package else []), "--dev", "/dev", "--proc", "/proc", *(w for d in ("/tmp", "/run", "/var/tmp", "/home") for w in ("--tmpfs", d)), "--bind", T, T, "--bind", bus, bus, "--die-with-parent", *own(("/tmp/.X11-unix",) * 2, *([(auth, auth)] if auth else []),
                   *([(program, "/usr/bin/g4-browser")] if E("ROUNDS_BROWSER") else []), *([(part, "/usr/lib/g4-browser")] if part else [])), "/usr/bin/g4-browser", command[1]]
    began = time.time(); browser = subprocess.Popen(command, env=env, stdout=open(LOG, "a"), stderr=subprocess.STDOUT); ended = None
    while not over.wait(2) and not ended:
        if browser.poll() is not None: ended = "browser"; print("the Browser ended:", browser.returncode)
        elif processes and processes[0] not in pages(): ended = "page"
        elif time.time() - began > float(E("ROUNDS_MOST") or 1500): ended = "time"
    took = time.time() - began
    if not ended: time.sleep(float(E("ROUNDS_REST") or 40)); look(ROUNDS, "   (after a rest)")
    print(f"{took / max(len(done), 1):.1f} s a round"); print("results: " + " ".join(f"{n}:{x}" for n, x in done)); checks(ended)
finally:
    if browser and browser.poll() is None: browser.terminate(); time.sleep(1); browser.kill()
    for p in pages():
        try: os.kill(p, signal.SIGKILL)
        except ProcessLookupError: pass      # (it has ended by itself meanwhile)
    shutil.rmtree(T, ignore_errors=True)
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
