#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The Browser loads no links ahead ("speculation rules"), and a style change costs a big page no more than a small one.

  browser-links-ahead.py            with a Browser built here from browser/g4-browser.c; on Linux with WebKitGTK, Xvfb and a compiler
  BROWSER=PATH browser-links-ahead.py   with that one, on the X server and the message bus there are (for a G4's own Browser)

1. The feature is off: a list of links to load ahead that isn't a list raises no error, as it isn't read. (WebKit only loads ahead over HTTPS, so
   a server here can't wait for the request.)
2. 400 changes of one element's colour, each seen through, in a page of 30 elements and in one of 5,000. WebKit up to 2.52 went through all
   elements for links after each (WebKit bug 311672): the big page then takes several times as long. (They stand in a box of their own, as a style pass
   does step through the changed element's neighbours.) From 2.54 on this part can't fail."""
import http.server, json, os, shutil, subprocess, sys, tempfile, threading, time
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); B = os.environ.get("BROWSER"); MOST = 2.0
if not B and not os.environ.get("AHEAD_TEST"):
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, AHEAD_TEST="1")).returncode)
T = tempfile.mkdtemp(prefix="ahead-", dir=os.environ.get("TMPDIR", "/var/tmp")); H = T + "/home"; os.makedirs(H); said = {}; bad = 0

PAGE = """<!DOCTYPE html><html><head><title>ahead</title></head>
<body><p id="p">a letter</p><script>
const turn = async n => { const p = document.getElementById("p"); let c; const t = performance.now(); for (let i = 0; i < n; i++) { p.style.color = i % 2 ? "#123456" : "#654321"; c = getComputedStyle(p).color; await 0; } return performance.now() - t; };
addEventListener("load", () => setTimeout(async () => {
	const say = (k, v) => fetch("/say", { method: "POST", body: JSON.stringify([k, v]) }); let read = false;
	const rules = document.createElement("script"); rules.type = "speculationrules"; rules.textContent = "not a list"; rules.onerror = () => { read = true; }; document.head.append(rules);
	await new Promise(done => setTimeout(done, 500)); rules.remove(); await say("read", read);
	const more = n => { const f = document.createElement("div"); for (let i = 0; i < n; i++) f.append(document.createElement(i % 5 ? "span" : "a")); document.body.append(f); };
	more(30); await turn(100); const small = []; for (let i = 0; i < 3; i++) small.push(await turn(400)); more(5000); await turn(100); const big = []; for (let i = 0; i < 3; i++) big.push(await turn(400));
	await say("times", [Math.min(...small), Math.min(...big)]);
}, 1500));</script></body></html>"""


class Pages(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass

    def do_GET(s):
        b = PAGE.encode()
        s.send_response(200); s.send_header("Content-Type", "text/html"); s.send_header("Content-Length", str(len(b))); s.end_headers(); s.wfile.write(b)

    def do_POST(s):
        k, v = json.loads(s.rfile.read(int(s.headers["Content-Length"]))); said[k] = v; s.send_response(200); s.send_header("Content-Length", "0"); s.end_headers()


def ok(good, what):
    global bad
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good


if not B and subprocess.run(["pkg-config", "--exists", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0"]).returncode: print("needs WebKitGTK's headers"); sys.exit(2)
try:
    if not B:
        B = T + "/g4-browser"; flags = subprocess.run(["pkg-config", "--cflags", "--libs", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0", "x11"], capture_output=True, text=True, check=True).stdout.split()
        subprocess.run(["gcc", "-O1", "-w", f"-I{ROOT}/browser", "-o", B, f"{ROOT}/browser/g4-browser.c", f"{ROOT}/browser/reader.c", *flags, "-lm"], check=True)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); threading.Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ, HOME=H, XDG_CONFIG_HOME=H + "/.config", XDG_CACHE_HOME=H + "/.cache", XDG_DATA_HOME=H + "/.local/share")
    p = subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); end = time.time() + int(os.environ.get("WAIT", 120))
    while "times" not in said and time.time() < end and p.poll() is None: time.sleep(.2)
    p.terminate()
    ok("times" in said, "the page came and said how long it took")
    ok(said.get("read") is False, "a page's list of links to load ahead isn't read")
    if "times" in said:
        a, b = said["times"]; ok(b < a * MOST, f"400 changes of a colour: {a:.0f} ms among 30 elements, {b:.0f} ms among 5,000 ({b / max(a, .1):.1f} times; {MOST:g} at most)")
finally:
    shutil.rmtree(T, ignore_errors=True)
print("ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad))
