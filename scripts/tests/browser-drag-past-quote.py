#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Text is selected with the mouse in an editor that has another editor inside it, as a quote in a post is made: the selection goes past the quote and never ends inside (our engine's patch 0291).

  browser-drag-past-quote.py               with a Browser built here from browser/g4-browser.c, on this computer's own WebKitGTK; needs Xvfb and a compiler
  BROWSER=PATH browser-drag-past-quote.py  with that one, on the X server and the message bus there are (for a G4's own Browser and engine)

The page's script does what editors do: when the keyboard's focus moves, it puts back the selection there was, and takes a selection's end out of the quote. On a WebKit without the patch
(2.54.5 too) a selection from below up into the quote moves the focus there, and the script goes round without end; here it gives up after 60 times. The rounds from below fail there."""
import ctypes, http.server, json, os, shutil, subprocess, sys, tempfile, threading, time
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1))
if not B and not os.environ.get("QUOTE_TEST"):
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, QUOTE_TEST="1")).returncode)
T = tempfile.mkdtemp(prefix="quote-", dir=os.environ.get("TMPDIR", "/var/tmp")); H = T + "/home"; os.makedirs(H); state = {}; bad = 0

# (each line is 30 pixels high, each letter some 12 wide)
PAGE = """<!DOCTYPE html><html><head><title>quote</title><style>body { margin: 0; font: 20px/30px monospace } p, #who { margin: 0; height: 30px; white-space: pre } [contenteditable] { outline: none }
input { font: inherit; height: 30px; padding: 0; border: 0; margin: 0; vertical-align: top } #inner { width: 180.6px } #field { width: 600px; display: block }</style></head><body><div id="post" contenteditable="true"><p>above one two</p><p>to <span contenteditable="false">somebody</span> three</p>
<div id="frame" contenteditable="false"><div id="who">who wrote it</div><div id="quote" contenteditable="true"><p>quoted four</p><p>quoted five</p></div></div><p>below six seven</p><p><input id="inner" value="inner ten">after it</p></div><p>plain eight nine</p><input id="field" value="field eleven">
<div id="other" contenteditable="true"><p>first twelve</p><p>second thirteen</p></div><script>
const $ = (id) => document.getElementById(id), s = getSelection(), post = $("post"); let turn = 0, times = 0, saved = null, last = [0, 0];
const say = () => fetch("/say", { method: "POST", body: JSON.stringify({ turn: ++turn, text: s.toString().replace(/\\s+/g, " ").trim(), field: ((f) => f.value === undefined ? "" : f.value.slice(f.selectionStart, f.selectionEnd))(document.activeElement), focus: document.activeElement.id, times, last }) });
const set = (r) => { s.removeAllRanges(); s.addRange(r); };
addEventListener("focusin", () => {
	if (++times > 60 || !s.rangeCount) return;
	const r = s.getRangeAt(0), a = $("frame").contains(r.startContainer), b = $("frame").contains(r.endContainer);
	if (a != b) { saved = r.cloneRange(); const m = r.cloneRange(); if (a) m.setStartAfter($("frame")); else m.setEndBefore($("frame")); set(m); } else if (saved) set(saved);
});
addEventListener("mousedown", (e) => { times = 0; saved = null; last = [e.clientX, e.clientY]; }, true);
for (const k of ["mousedown", "mouseup", "keyup"]) addEventListener(k, () => setTimeout(say, 0), true);
addEventListener("load", say);
</script></body></html>"""


class Pages(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass

    def do_GET(s):
        if s.path != "/": s.send_error(404); return
        d = PAGE.encode(); s.send_response(200); s.send_header("Content-Type", "text/html; charset=utf-8"); s.send_header("Content-Length", str(len(d))); s.end_headers(); s.wfile.write(d)

    def do_POST(s):
        global state
        d = json.loads(s.rfile.read(int(s.headers["Content-Length"]))); s.send_response(200); s.send_header("Content-Length", "0"); s.end_headers()
        if d["turn"] > state.get("turn", 0): state = d


def ok(good, what):
    global bad
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good


def until(what, seconds=30):
    end = time.time() + seconds * LONG
    while time.time() < end:
        if what(): return True
        time.sleep(.05)
    return False


def move(a, b): t.XTestFakeMotionEvent(d, -1, int(a), int(b), now); x.XSync(d, 0); time.sleep(.02 * LONG)
def button(on):   # (nothing is clicked once the Browser has ended: something else would be under the mouse)
    if p.poll() is not None: ok(False, "the Browser is still there"); raise SystemExit(1)
    t.XTestFakeButtonEvent(d, 1, on, now); x.XSync(d, 0); time.sleep(.05 * LONG)


def drag(line, letter, to, letter2):   # from between two letters to between two others, in 24 steps
    move(at[0] + 700, at[1] + 400); n = state["turn"]; button(1); button(0); until(lambda: state["turn"] >= n + 2)   # (a click beside it all: nothing is selected)
    time.sleep(.6 * LONG); n = state["turn"]; a, b, c, e = at[0] + letter * wide, at[1] + 30 * line + 15, at[0] + letter2 * wide, at[1] + 30 * to + 15; move(a, b); button(1)
    for i in range(1, 25): move(a + (c - a) * i / 24, b + (e - b) * i / 24)
    button(0); until(lambda: state["turn"] >= n + 2); time.sleep(.3 * LONG); return state


def shift_click(line, letter, to, letter2):   # a click, and one with Shift
    move(at[0] + 700, at[1] + 400); n = state["turn"]; button(1); button(0); until(lambda: state["turn"] >= n + 2); shift = x.XKeysymToKeycode(d, ctypes.c_ulong(0xffe1))
    time.sleep(.6 * LONG); n = state["turn"]; move(at[0] + letter * wide, at[1] + 30 * line + 15); button(1); button(0); until(lambda: state["turn"] >= n + 2); time.sleep(.6 * LONG); n = state["turn"]
    t.XTestFakeKeyEvent(d, shift, 1, now); move(at[0] + letter2 * wide, at[1] + 30 * to + 15); button(1); button(0); t.XTestFakeKeyEvent(d, shift, 0, now); x.XSync(d, 0); until(lambda: state["turn"] >= n + 3); time.sleep(.3 * LONG); return state


def round_(what, where, want, focus, how=drag, field=""):
    s = how(*where); good = (s["text"] == want or field) and s["field"] == field and s["focus"] == focus and s["times"] <= 2; s = dict(s, text=s["field"] if field else s["text"]); want = field or want
    ok(good, what if good else f"{what}: selected “{s['text']}”, not “{want}”; the focus is at {s['focus'] or 'nothing'} and moved {'without end' if s['times'] > 60 else str(s['times']) + ' times'}")


if not B and subprocess.run(["pkg-config", "--exists", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0"]).returncode: print("needs WebKitGTK's headers"); sys.exit(2)
try:
    if not B:
        B = T + "/g4-browser"; flags = subprocess.run(["pkg-config", "--cflags", "--libs", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0", "x11"], capture_output=True, text=True, check=True).stdout.split()
        subprocess.run(["gcc", "-O1", "-w", f"-I{ROOT}/browser", "-o", B, f"{ROOT}/browser/g4-browser.c", f"{ROOT}/browser/reader.c", *flags, "-lm"], check=True)
    x, t = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6"); x.XOpenDisplay.restype = ctypes.c_void_p; d = ctypes.c_void_p(x.XOpenDisplay(None)); now = ctypes.c_ulong(0)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); threading.Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ, HOME=H, XDG_CONFIG_HOME=H + "/.config", XDG_CACHE_HOME=H + "/.cache", XDG_DATA_HOME=H + "/.local/share")
    p = subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    ok(until(lambda: state, 120), "the page came"); time.sleep(1.5 * LONG); w, h = x.XDisplayWidth(d, 0) // 2, x.XDisplayHeight(d, 0) // 2; wide = 12.04
    move(w, h); button(1); button(0)
    if not until(lambda: state["last"] != [0, 0]): ok(False, "a click arrives"); raise SystemExit(1)
    at = [w - state["last"][0], h - state["last"][1]]

    round_("from below up into the quote: it ends after the quote", (5, 9, 4, 3), "below six", "post")
    round_("from below up onto who wrote it: it ends after the quote", (5, 9, 2, 3), "below six", "post")
    round_("from below up past the quote: all of it is selected", (5, 9, 0, 6), "one two to somebody three who wrote it quoted four quoted five below six", "post")
    round_("from above down into the quote: it ends before the quote", (0, 6, 3, 8), "one two to somebody three", "post")
    round_("from above down past the quote: all of it is selected", (0, 6, 5, 9), "one two to somebody three who wrote it quoted four quoted five below six", "post")
    round_("from inside the quote down out of it: it stays inside", (3, 7, 5, 9), "four quoted five", "quote")
    round_("from inside the quote up out of it: it stays inside", (4, 6, 0, 6), "quoted four quoted", "quote")
    round_("within the quote", (3, 7, 4, 6), "four quoted", "quote")
    round_("over a name that can't be edited", (1, 17, 1, 1), "o somebody three", "post")
    round_("in the text beside the editor", (7, 6, 7, 11), "eight", "")
    round_("in another editor, down", (9, 6, 10, 6), "twelve second", "other")
    round_("in another editor, up", (10, 6, 9, 6), "twelve second", "other")
    round_("in a field", (8, 6, 8, 12), "", "field", field="eleven")
    round_("in a field inside the editor", (6, 6, 6, 9), "", "inner", field="ten")
    round_("a click and one with Shift, up past the quote", (5, 9, 0, 6), "one two to somebody three who wrote it quoted four quoted five below six", "post", shift_click)
    round_("a click and one with Shift, down past the quote", (0, 6, 5, 9), "one two to somebody three who wrote it quoted four quoted five below six", "post", shift_click)
    for what, where in (("up into the quote", (5, 9, 4, 3)), ("down into the quote", (0, 6, 3, 8))):
        s = shift_click(*where); ok(s["times"] <= 60, f"a click and one with Shift, {what}: it comes to an end")
    p.terminate()
finally:
    try: p.kill()
    except NameError: pass
    shutil.rmtree(T, ignore_errors=True)
print("ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad))
