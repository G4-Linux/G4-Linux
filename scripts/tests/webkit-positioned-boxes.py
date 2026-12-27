#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Boxes with position:absolute or fixed that don't say how high up they are: they go where they belong after every change, and a page that has many of them doesn't lay
them all out for each letter that's typed (our engine's patch 0284).

  webkit-positioned-boxes.py               with a Browser built here from browser/g4-browser.c, on this computer's own WebKitGTK; needs Xvfb and a compiler
  BROWSER=PATH webkit-positioned-boxes.py  with that one, on the X server and the message bus there are (for a G4's own Browser and engine)

1. Places: some 45 ways to move such a box (text above it grows, floats, line breaks, columns, other writing directions, scrolling, layers, ...) with 25 kinds of box. After each change all is
   measured, laid out anew from nothing and measured again: both have to say the same. KNOWN: where WebKit itself (2.52, without our patch) doesn't manage that.
2. Time: a letter in a page with 400 hidden labels against one in the same page whose labels say "top: 0; left: 0". Without 0284 it takes many times as long, so this part fails on a WebKit
   that isn't ours: WebKit's own main branch lays them all out as of 27 December 2026."""
import http.server, json, os, shutil, subprocess, sys, tempfile, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.realpath(os.path.join(HERE, "../..")); B = os.environ.get("BROWSER"); MOST = 3.0
KNOWN = {"the container scrolls", "a sticky part", "fixed inside moved", "in the middle of a flexbox", "an inline container"}
if not B and not os.environ.get("BOXES_TEST"):
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, BOXES_TEST="1")).returncode)
T = tempfile.mkdtemp(prefix="boxes-", dir=os.environ.get("TMPDIR", "/var/tmp")); H = T + "/home"; os.makedirs(H); said = {}; bad = 0; PAGE = open(os.path.join(HERE, "webkit-positioned-boxes.html"), "rb").read()


class Pages(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass

    def do_GET(s):
        s.send_response(200); s.send_header("Content-Type", "text/html; charset=utf-8"); s.send_header("Content-Length", str(len(PAGE))); s.end_headers(); s.wfile.write(PAGE)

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
    p = subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); end = time.time() + int(os.environ.get("WAIT", 600))
    while "letters" not in said and "error" not in said and time.time() < end and p.poll() is None: time.sleep(.2)
    p.terminate()
    ok("error" not in said and "letters" in said, "the page came and tried everything" + (": " + said["error"] if "error" in said else ""))
    if "places" in said:
        n, wrong = said["places"]; other = [w for w in wrong if w[0] not in KNOWN]
        ok(n > 4000, f"{n} changes measured"); ok(not other, f"each box is where a layout from nothing puts it ({len(wrong) - len(other)} that WebKit itself misses)" if not other else f"{len(other)} boxes aren't where a layout from nothing puts them")
        for w in other[:8]: print(f"        {w[0]} | {w[1]} | change {w[2]}: {w[3]}")
    if "letters" in said:
        none, many, placed = said["letters"]; ok(many < placed * MOST, f"a letter: {none:.2f} ms without hidden labels, {many:.2f} ms with 400, {placed:.2f} ms with 400 that say where they belong ({many / max(placed, .001):.1f} times; {MOST:g} at most)")
finally:
    shutil.rmtree(T, ignore_errors=True)
print("ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad))
