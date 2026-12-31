#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A text that comes in pieces reaches the page whole, in its order and in time, however the page reads it (our engine's patch 0298 gives a slow page several pieces at once).

  browser-streams.py               with a Browser built here from browser/g4-browser.c, on this computer's own WebKitGTK; needs Xvfb and a compiler
  BROWSER=PATH browser-streams.py  with that one, on the X server and the message bus there are (for a G4's own Browser and engine)
  LONG=3                           for a slow computer: what the way from here to the page may take, and all waits, this many times as long
  ONLY=word                        only the rounds with this word in their name

This program is the server. It knows when it sent each byte, and the page says when it had it and when it was at work itself. No byte may come later than 250 ms after it was sent, the page's own work and
100 ms for the way not counted, and the first one doesn't wait at all. "turns" is a page that asks for the next piece when it has had the last one: it may not get slower than with the patch's switch off.
Without BROWSER nothing is gathered, so the round that wants to see that is left out."""
import base64, hashlib, http.server, json, os, shutil, socket, statistics, struct, subprocess, sys, tempfile, threading, time, urllib.parse
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); GIVEN = B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1)); ONLY = os.environ.get("ONLY", "")
if not B and not os.environ.get("STREAMS_TEST"):
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, STREAMS_TEST="1")).returncode)
T = tempfile.mkdtemp(prefix="streams-", dir=os.environ.get("TMPDIR", "/var/tmp")); bad = looked = 0; said, sent, closed, asks, bodies = {}, {}, {}, {}, {}; more = threading.Semaphore(0); TURNS = 30
WAY, HOLD = .1 * LONG, .25

TEXT = "".join(f"{i}: Ärger mit Ölgemälden, 日本語, 🐨 und naïve Smørrebrød. " for i in range(900)).encode(); WHOLE = TEXT[:2400].decode(errors="ignore").encode()      # (it ends with a whole letter)
def cut(data, *sizes):     # in pieces of these sizes, over and over
    out, at, i = [], 0, 0
    while at < len(data): out.append(data[at:at + sizes[i % len(sizes)]]); at += sizes[i % len(sizes)]; i += 1
    return out


# name: (how the page reads, its work for each piece in ms, the pieces, seconds between them, how it ends, what it's said to be)
PLAIN = "text/plain; charset=utf-8"
ROUNDS = {
    "every 33 ms": ("read", 20, cut(TEXT[:1500], 25), .033, "end", PLAIN),
    "every 33 ms, a quick page": ("read", 0, cut(TEXT[:1500], 25), .033, "end", PLAIN),
    "every 5 ms": ("read", 20, cut(TEXT[:4000], 13), .005, "end", PLAIN),
    "one byte at a time": ("read", 10, cut(TEXT[:400], 1), .005, "end", PLAIN),
    "large ones": ("read", 20, cut(TEXT * 20, 65536), .02, "end", PLAIN),
    "all sizes": ("read", 15, cut(TEXT, 1, 3000, 17, 20000, 5, 5, 5, 400), .02, "end", PLAIN),
    "cut within the letters": ("decoder", 20, cut(WHOLE, 7, 11, 2, 3), .008, "end", PLAIN),
    "two transforms after one another": ("transforms", 20, cut(WHOLE, 7, 11, 2, 3), .008, "end", PLAIN),
    "JSON in lines": ("read", 20, [json.dumps({"n": i, "text": "wörd"}).encode() + b"\n" for i in range(120)], .01, "end", "application/x-ndjson"),
    "not a text": ("read", 20, cut(bytes(range(256)) * 12, 40), .02, "end", "application/octet-stream"),
    "for await": ("each", 20, cut(TEXT[:2400], 25), .015, "end", PLAIN),
    "into a buffer of the page's": ("buffer", 10, cut(TEXT[:3000], 25), .01, "end", PLAIN),
    "a page that takes its time between the pieces": ("slowly", 10, cut(TEXT[:900], 25), .02, "end", PLAIN),
    "clone()": ("clone", 15, cut(TEXT[:3000], 25), .012, "end", PLAIN),
    "tee()": ("tee", 15, cut(TEXT[:3000], 25), .012, "end", PLAIN),
    "text()": ("text", 0, cut(TEXT[:3000], 25), .008, "end", PLAIN),
    "in a worker": ("worker", 20, cut(TEXT[:2400], 25), .012, "end", PLAIN),
    "a break at the end": ("read", 20, cut(TEXT[:1500], 25), .045, "break", PLAIN),
    "a break at once": ("read", 20, cut(TEXT[:60], 25), .045, "break", PLAIN),
    "the page aborts": ("abort", 20, cut(TEXT, 25), .012, "end", PLAIN),
    "the page cancels": ("cancel", 20, cut(TEXT, 25), .012, "end", PLAIN),
    "it's gathered": ("read", 30, cut(TEXT[:2500], 25), .033, "end", PLAIN),
    "events": ("events", 15, None, .01, "", ""),
    "turns": ("turns", 15, None, 0, "", ""),
    "turns, by WebSocket": ("socket", 15, None, 0, "", ""),
}
# (the events of three connections: the first breaks within a message, the second ends as it should)
EVENTS = [("message" if i % 3 == 0 else "wörd" if i % 3 == 1 else "tick", str(i), f"line {i}\nänd {i * i}" if i % 4 == 0 else f"größe {i}") for i in range(150)]
def event(e): return "".join([f"event: {e[0]}\n" if e[0] != "message" else "", f"id: {e[1]}\r\n", *(f"data: {l}\n" for l in e[2].split("\n")), "\n"]).encode()


PAGE = """<!DOCTYPE html><meta charset="utf-8"><title>streams</title><body><p id="p">text</p><script>
const how = %s, ms = %d, name = %s, next = %s, busy = [], marks = [], parts = [], others = [], now = () => Date.now() / 1000, url = "/stream?" + encodeURIComponent(name); let total = 0, extra = {};
const work = () => { const from = now(); p.textContent = total + " bytes"; p.offsetHeight; while (now() - from < ms / 1000); busy.push([from, now()]); };
const take = (v) => { if (typeof v == "string") v = new TextEncoder().encode(v); total += v.length; parts.push(v); marks.push([total, now()]); work(); };
const all = async (r, f) => { for (;;) { const { done, value } = await r.read(); if (done) return; f(value); } };
const two = async (a, b) => { await Promise.all([all(a.getReader(), take), (async () => { const r = b.getReader(); for (;;) { const { done, value } = await r.read(); if (done) return; others.push(value); await new Promise((f) => setTimeout(f, 30)); } })()]); };
const ways = {
  read: async () => all((await fetch(url)).body.getReader(), take),
  each: async () => { const b = (await fetch(url)).body; if (!b[Symbol.asyncIterator]) { extra.none = true; return all(b.getReader(), take); } for await (const v of b) take(v); },
  decoder: async () => { const d = new TextDecoder(); await all((await fetch(url)).body.getReader(), (v) => { extra.odd |= (v[0] & 0xc0) == 0x80; take(d.decode(v, { stream: true })); }); take(d.decode()); },
  transforms: async () => all((await fetch(url)).body.pipeThrough(new TextDecoderStream()).pipeThrough(new TransformStream({ transform(v, c) { for (const l of v.split(/(?<=[ ,])/)) c.enqueue(l); } })).pipeThrough(new TransformStream({ transform(v, c) { c.enqueue(v); } })).getReader(),
    (v) => { if (marks.length && now() - marks.at(-1)[1] < .004) { v = new TextEncoder().encode(v); total += v.length; parts.push(v); marks.push([total, now()]); } else take(v); }),
  buffer: async () => { const r = (await fetch(url)).body.getReader({ mode: "byob" }); let b = new ArrayBuffer(60); for (;;) { const { done, value } = await r.read(new Uint8Array(b)); if (done) return; take(value.slice()); b = value.buffer; } },
  slowly: async () => { const r = (await fetch(url)).body.getReader(); for (;;) { const { done, value } = await r.read(); if (done) return; take(value); const from = now(); await new Promise((f) => setTimeout(f, 40)); busy.push([from, now()]); } },
  clone: async () => { const a = await fetch(url), b = a.clone(); await two(a.body, b.body); },
  tee: async () => two(...(await fetch(url)).body.tee()),
  text: async () => { const t = await (await fetch(url)).text(); parts.push(new TextEncoder().encode(t)); },
  worker: () => new Promise((done, no) => { const w = new Worker(URL.createObjectURL(new Blob([`onmessage = async (e) => { const now = () => Date.now() / 1000, marks = [], busy = [], parts = []; let total = 0; try { const r = (await fetch(e.data)).body.getReader();
      for (;;) { const { done, value } = await r.read(); if (done) break; total += value.length; parts.push(value); marks.push([total, now()]); const from = now(); while (now() - from < ${ms / 1000}); busy.push([from, now()]); } postMessage([marks, busy, parts]); } catch (x) { postMessage(String(x)); } }`])));
    w.onmessage = (e) => { if (typeof e.data == "string") return no(e.data); marks.push(...e.data[0]); busy.push(...e.data[1]); parts.push(...e.data[2]); done(); }; w.postMessage(new URL(url, location).href); }),
  abort: async () => { const c = new AbortController(), r = (await fetch(url, { signal: c.signal })).body.getReader(); try { for (;;) { const { done, value } = await r.read(); if (done) break; take(value); if (total > 1500 && !extra.at) { extra.at = total; setTimeout(() => { extra.at = now(); c.abort(); }, 45); } } } catch (x) { extra.why = x.name; } await new Promise((f) => setTimeout(f, 600)); extra.after = marks.at(-1)[1] - extra.at; },
  cancel: async () => { const r = (await fetch(url)).body.getReader(); let waits; while (total < 1500) take((await r.read()).value); waits = r.read(); extra.cancelled = String(await r.cancel("enough")); waits = await waits; extra.done = waits.done || !!waits.value; extra.again = (await r.read()).done; await new Promise((f) => setTimeout(f, 600)); },
  events: () => new Promise((done) => { const s = new EventSource("/events"), had = extra.had = []; extra.opened = 0; extra.errors = 0; s.onopen = () => extra.opened++; s.onerror = () => extra.errors++;
    const take = (e) => { had.push([e.type, e.lastEventId, e.data, now()]); work(); }; for (const n of ["message", "wörd", "tick"]) s.addEventListener(n, take); s.addEventListener("last", () => { s.close(); setTimeout(done, 300); }); }),
  turns: async () => { let from; await all((await fetch("/turns")).body.getReader(), (v) => { from = from || now(); marks.push([++total, now()]); work(); fetch("/more"); }); extra.took = now() - from; },
  socket: async () => { const s = new WebSocket("ws://" + location.host + "/socket"); await new Promise((f, no) => { s.onopen = f; s.onerror = no; }); let from; await all((await fetch("/turns")).body.getReader(), (v) => { from = from || now(); marks.push([++total, now()]); work(); s.send("more"); }); extra.took = now() - from; s.close(); } };
addEventListener("load", async () => { await new Promise((f) => setTimeout(f, 300)); let end = "end"; extra.hidden = document.hidden; try { await ways[how](); } catch (x) { end = String(x); } extra.hidden2 = document.hidden;
  const q = "?" + encodeURIComponent(name); await fetch("/bytes" + q, { method: "POST", body: new Blob(parts) }); if (others.length) await fetch("/others" + q, { method: "POST", body: new Blob(others) });
  await fetch("/said" + q, { method: "POST", body: JSON.stringify({ end, marks, busy, extra }) }); if (next) location.replace(next); });
</script></body>"""


class Pages(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"; disable_nagle_algorithm = True
    def log_message(s, *a): pass

    def send(s, kind, data):
        s.send_response(200); s.send_header("Content-Type", kind); s.send_header("Content-Length", str(len(data))); s.send_header("Cache-Control", "no-store"); s.end_headers(); s.wfile.write(data)

    def begin(s, kind): s.send_response(200); s.send_header("Content-Type", kind); s.send_header("Cache-Control", "no-store"); s.send_header("Transfer-Encoding", "chunked"); s.end_headers()
    def piece(s, data): s.wfile.write(b"%x\r\n%s\r\n" % (len(data), data))

    def finish_(s, how):
        if how == "break": s.wfile.flush(); s.connection.shutdown(socket.SHUT_RDWR); s.close_connection = True
        else: s.wfile.write(b"0\r\n\r\n")

    def do_GET(s):
        path, _, q = s.path.partition("?"); name = urllib.parse.unquote(q)
        if path == "/page":
            name, _, then = name.partition("|"); how, ms, *_ = ROUNDS[name]; s.send("text/html; charset=utf-8", (PAGE % (json.dumps(how), ms, json.dumps(name), json.dumps(following.get(name) if not then else None))).encode())
        elif path == "/front": s.send("text/html", b"<!DOCTYPE html><title>front</title>front")
        elif path == "/stream":
            _, _, pieces, gap, end, kind = ROUNDS[name]; n, t = 0, []; sent[name] = t; s.begin(kind); time.sleep(.1)
            try:
                for d in pieces:
                    if n: time.sleep(gap)
                    n += len(d); t.append((n, time.time())); s.piece(d)
                s.finish_(end)
            except OSError: s.close_connection = True; closed[name] = n
        elif path == "/events":
            last = s.headers.get("Last-Event-ID"); n = len(asks.setdefault("events", [])); asks["events"].append(last); at = 0 if last is None else int(last) + 1; t = sent.setdefault("events", {}); s.begin("text/event-stream")
            s.piece(b"retry: 200\n: a remark\n\n"); todo = EVENTS[at:[60, 110, len(EVENTS)][min(n, 2)]]
            for e in todo:
                data = event(e); k = len(data) * int(e[1]) % len(data) or 1; t.setdefault(int(e[1]), time.time()); s.piece(data[:k]); s.piece(data[k:]); time.sleep(.01)
            if n == 0: s.piece(event(EVENTS[60])[:-4]); s.finish_("break")
            elif n == 1: s.finish_("end")
            else: s.piece(b"event: last\ndata: x\n\n"); time.sleep(1); s.finish_("end")
        elif path == "/turns":
            while more.acquire(blocking=False): pass
            s.begin(PLAIN)
            for i in range(TURNS): s.piece(b"piece %d " % i); more.acquire(timeout=20)
            s.finish_("end")
        elif path == "/more": more.release(); s.send("text/plain", b"")
        elif path == "/socket":
            key = base64.b64encode(hashlib.sha1((s.headers["Sec-WebSocket-Key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode(); s.close_connection = True
            s.send_response(101); s.send_header("Upgrade", "websocket"); s.send_header("Connection", "Upgrade"); s.send_header("Sec-WebSocket-Accept", key); s.end_headers()
            while len(h := s.rfile.read(2)) == 2 and h[0] & 15 != 8: s.rfile.read(4 + (h[1] & 127)); more.release()
        else: s.send_error(404)

    def do_POST(s):
        path, _, q = s.path.partition("?"); name = urllib.parse.unquote(q); d = s.rfile.read(int(s.headers["Content-Length"])); s.send("text/plain", b"")
        if path == "/said": said[name] = json.loads(d)
        else: bodies[path[1:], name] = d


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1


def start(*urls, **more_env):
    home = tempfile.mkdtemp(dir=T); env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=home + "/.config", XDG_CACHE_HOME=home + "/.cache", XDG_DATA_HOME=home + "/.local/share", **more_env)
    return subprocess.Popen([B, *(site + u for u in urls)], env=env, stdout=subprocess.DEVNULL, stderr=open(os.environ.get("ERR", "/dev/null"), "a"))


def hear(p, name, seconds=60):
    end = time.time() + seconds * max(LONG, 1)
    while name not in said and time.time() < end and p.poll() is None: time.sleep(.05)
    if name in said: return said[name]
    ok(False, f"{name}: " + ("the page answers" if p.poll() is None else "the Browser is still there")); return None


def link(names): return {a: "/page?" + urllib.parse.quote(b) for a, b in zip(names, names[1:])}
def end(p): p.terminate(); p.wait(20)


def late(t, marks, busy):     # how long the bytes waited, in seconds, the page's own work not counted: (the first, the longest)
    out, k = [], 0
    for n, at in t:
        while k < len(marks) and marks[k][0] < n: k += 1
        if k == len(marks): break
        had = marks[k][1]; out.append(had - at - sum(max(0, min(b, had) - max(a, at)) for a, b in busy))
    return (out[0], max(out)) if out else (99, 99)


firsts = []
def judge(name, r):
    how, ms, pieces, gap, end_, _ = ROUNDS[name]; want = b"".join(pieces); had = bodies.get(("bytes", name), b""); x = r["extra"]; n = len(r["marks"]); first, longest = late(sent[name], r["marks"], r["busy"])
    if how not in ("text",): firsts.append(first)
    times = "" if how == "text" else f"; {len(sent[name])} pieces, {n} for the page, the first after {first * 1000:.0f} ms, the longest wait {longest * 1000:.0f} ms"
    if how in ("abort", "cancel"):
        ok(want.startswith(had) and 1500 <= len(had) < len(want) - 1000, f"{name}: the page had {len(had)} bytes, as they were sent{times}")
        if how == "abort": ok(x.get("why") == "AbortError" and x["after"] < WAY, f"{name}: the read ends with {x.get('why')}, and nothing comes after it")     # (what the page's stream had already may)
        else: ok(x["done"] and x["again"] and x["cancelled"] == "undefined", f"{name}: the read that waited gets its answer, and the next one is told that it's over")
        until = time.time() + 5 * LONG
        while name not in closed and time.time() < until: time.sleep(.05)
        ok(name in closed, f"{name}: the server is told"); return
    ok(had == want, f"{name}: the same {len(want)} bytes" + ("" if had == want else f" (there are {len(had)}, the first other one at {next((i for i, (a, b) in enumerate(zip(had, want)) if a != b), min(len(had), len(want)))})") + times)
    if (o := bodies.get(("others", name))) is not None or how in ("clone", "tee"): ok(o == want, f"{name}: and in the other one of the two")
    ok(r["end"] == "end" if end_ == "end" else "Error" in r["end"], f"{name}: it ends with: {r['end'][:80]}")
    if how != "text": ok(longest <= HOLD + WAY, f"{name}: no byte waits longer than {(HOLD + WAY) * 1000:.0f} ms")
    if how == "decoder": ok(x.get("odd"), f"{name}: (some pieces do begin in the middle of a letter)")
    if x.get("none"): print("      (this engine has no \"for await\" here)")


def judge_events(r):
    x = r["extra"]; had = [tuple(e[:3]) for e in x["had"]]; same = had == EVENTS
    ok(same, f"events: {len(had)} of {len(EVENTS)}, each once, in their order, with name and number" + ("" if same else f"; the first other one: {next(((a, b) for a, b in zip(had, EVENTS) if a != b), 'at the end')}"))
    ok(asks["events"] == [None, "59", "109"], f"events: after a break it asks for what comes after the last whole one: {asks['events']}"); ok(x["errors"] == 2 and x["opened"] == 3, f"events: opened {x['opened']} times, {x['errors']} breaks")
    waits = [e[3] - sent["events"][int(e[1])] - sum(max(0, min(b, e[3]) - max(a, sent["events"][int(e[1])])) for a, b in r["busy"]) for e in x["had"]]; ok(max(waits) <= HOLD + WAY, f"events: the longest wait {max(waits) * 1000:.0f} ms")


if not B and subprocess.run(["pkg-config", "--exists", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0"]).returncode: print("needs WebKitGTK's headers"); sys.exit(2)
p = None
try:
    if not B:
        B = T + "/g4-browser"; flags = subprocess.run(["pkg-config", "--cflags", "--libs", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0", "x11"], capture_output=True, text=True, check=True).stdout.split()
        subprocess.run(["gcc", "-O1", "-w", f"-I{ROOT}/browser", "-o", B, f"{ROOT}/browser/g4-browser.c", f"{ROOT}/browser/reader.c", *flags, "-lm"], check=True)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); server.daemon_threads = True; server.handle_error = lambda *a: None; threading.Thread(target=server.serve_forever, daemon=True).start(); site = f"http://127.0.0.1:{server.server_port}"
    chosen = [n for n in ROUNDS if ONLY in n and (GIVEN or n != "it's gathered")]; plain = [n for n in chosen if not n.startswith("turns")]; turns = [n for n in chosen if n.startswith("turns")]
    if plain:
        following = link(plain); p = start("/page?" + urllib.parse.quote(plain[0]))
        for n in plain:
            if (r := hear(p, n)) is None: raise SystemExit(1)
            judge_events(r) if n == "events" else judge(n, r)
            if n == "it's gathered": ok(len(r["marks"]) <= .6 * len(sent[n]), f"{n}: a page that needs 30 ms for one has {len(r['marks'])} instead of {len(sent[n])}")
        end(p)
        if len(firsts) > 4: ok(statistics.median(firsts) <= WAY, f"the first piece comes after {statistics.median(firsts) * 1000:.0f} ms, in the middle of {len(firsts)} rounds")
    if turns:     # with the switch and without, twice each, the better one
        took = {}
        for i in range(4):
            following = link(turns); p = start("/page?" + urllib.parse.quote(turns[0]), **({"WEBKIT_STREAM_PIECES_AT_ONCE": "1"} if i % 2 == 0 else {}))
            for n in turns:
                said.pop(n, None)
            for n in turns:
                if (r := hear(p, n)) is None: raise SystemExit(1)
                if len(r["marks"]) != TURNS: ok(False, f"{n}: {len(r['marks'])} pieces")
                took.setdefault((n, i % 2), []).append(r["extra"]["took"])
            end(p)
        for n in turns: a, b = min(took[n, 0]), min(took[n, 1]); ok(b <= 1.15 * a + .02, f"{n}: {TURNS} of them take {b:.2f} s, and {a:.2f} s with the switch off")
    if not ONLY or ONLY in "a tab that nobody sees":
        n = "every 33 ms"; said.pop(n, None); following = {}; p = start("/front", "/page?" + urllib.parse.quote(n))
        if r := hear(p, n): ok(r["extra"]["hidden"] and r["extra"]["hidden2"], "a tab that nobody sees:"); judge(n, r)
        end(p)
finally:
    if p and p.poll() is None: p.kill()
    shutil.rmtree(T, ignore_errors=True)
print("NOTHING TESTED: no case has that name" if not looked else "ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad) if looked else 2)
