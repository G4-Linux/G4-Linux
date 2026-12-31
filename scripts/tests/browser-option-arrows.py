#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Option with Left or Right in the Browser: a word along where something is being written, the page before or after otherwise; and Command with [ or ], which always go there.

  browser-option-arrows.py               with a Browser built here from browser/g4-browser.c, on this computer's own WebKitGTK; needs Xvfb and a compiler
  BROWSER=PATH browser-option-arrows.py  with that one, on the X server, the message bus and the desktop there are (for a G4's own Browser and engine)

The page has the key first, and the window gets what it leaves over: our engine's patch 0306. On a WebKit without it a small library stands in for the part in WebKit's window (it lets go of such a key as the
patch does), and the rounds marked "our engine" are left out: a slider, radio buttons, a menu, a date and a page wider than the window take the key there. Option's word steps in a page come from
libg4-appearance, which every program on a G4 Linux desktop loads; here it's built from apps/settings/appearance-module.c."""
import ctypes, http.server, json, os, shutil, subprocess, sys, tempfile, threading, time
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1)); ours = bool(B)
if not B and not os.environ.get("OPTION_TEST"):
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, OPTION_TEST="1")).returncode)
T = tempfile.mkdtemp(prefix="option-", dir=os.environ.get("TMPDIR", "/var/tmp")); H = T + "/home"; os.makedirs(H); state = {}; bad = 0; order = ""; asked = []
STAND_IN = r"""#define _GNU_SOURCE
#include <gtk/gtk.h>
#include <dlfcn.h>
gboolean gdk_event_get_keyval(const GdkEvent *e, guint *k)   /* (asked for by WebKit's window with no event being handled: that's a key the page has left over) */
{
	static gboolean (*real)(const GdkEvent *, guint *); GdkModifierType s = 0; GdkEvent *now;
	if (!real) real = dlsym(RTLD_NEXT, "gdk_event_get_keyval");
	gboolean r = real(e, k);
	if (r && (*k == GDK_KEY_Left || *k == GDK_KEY_Right) && gdk_event_get_state(e, &s) && (s & gtk_accelerator_get_default_mod_mask()) == GDK_MOD1_MASK) {
		if ((now = gtk_get_current_event())) gdk_event_free(now); else *k = GDK_KEY_VoidSymbol;
	}
	return r;
}
"""
TEXT = "one two three"
PAGE = r"""<!DOCTYPE html><html><head><meta charset="utf-8"><title>NAME</title><style>body { margin: 0; font: 16px/20px serif } #wide { width: WIDEpx; height: 1px } input, textarea, select, button, #editor, iframe { display: block; box-sizing: border-box; width: 200px; height: 24px; margin: 1px 4px; border: 1px solid #888; padding: 0 }</style></head><body>
<div id="wide"></div><b id="nothing">NAME</b> <input id="field"><input id="search" type="search"><textarea id="lines"></textarea><div id="editor" contenteditable="true"></div><iframe id="frame" src="FRAME"></iframe><div id="open"></div><div id="closed"></div><div id="inside"></div>
<input id="readonly" readonly><button id="button">b</button><input id="check" type="checkbox"><input type="radio" name="r"><input id="radio" type="radio" name="r" checked><input type="radio" name="r"><input id="slider" type="range" value="50">
<input id="date" type="date" value="2026-12-31"><select id="menu"><option>a<option selected>b<option>c</select><button id="own">own</button><script>
const $ = (id) => document.getElementById(id), text = "TEXT"; let cur = $("nothing"), inner = null, taken = 0, press = null;
const roots = { open: $("open").attachShadow({ mode: "open" }), closed: $("closed").attachShadow({ mode: "closed" }), inside: $("inside").attachShadow({ mode: "open" }) };
roots.open.innerHTML = roots.closed.innerHTML = "<input>"; roots.inside.innerHTML = '<div contenteditable="true"></div>';
const find = (id) => roots[id] ? roots[id].firstChild : $(id);
const caret = (e) => { if (e == $("frame")) return inner; if (!e.isContentEditable) { try { return [e.selectionStart, e.selectionEnd]; } catch (x) { return null; } }
    const s = getSelection(), r = s.getComposedRanges ? s.getComposedRanges({ shadowRoots: Object.values(roots) })[0] : s.rangeCount ? s.getRangeAt(0) : null; return r && [r.startOffset, r.endOffset]; };
const choices = () => JSON.stringify([$("slider").value, $("date").value, $("menu").selectedIndex, $("radio").checked, scrollX]);
const say = () => fetch("/say", { method: "POST", body: JSON.stringify({ page: "NAME", time: Date.now(), caret: caret(cur), taken, press, choices: choices() }) }).then((r) => r.text()).then((o) => { if (o) obey(o); });
const put = (id) => { cur = find(id); if (id == "nothing") { document.activeElement.blur(); getSelection().removeAllRanges(); return; } if (id == "frame") { cur.contentWindow.focus(); cur.contentWindow.postMessage("focus", "*"); return; }
    if (cur.isContentEditable) { cur.textContent = text; cur.focus(); getSelection().setBaseAndExtent(cur.firstChild, text.length, cur.firstChild, text.length); return; }
    if (["field", "search", "lines", "open", "closed", "readonly"].includes(id)) cur.value = text; cur.focus(); if (cur.value == text) cur.setSelectionRange(text.length, text.length); };
const obey = (o) => { if (o == "scroll") { put("nothing"); scrollTo(200, 0); } else if (o == "late") { put("nothing"); setTimeout(() => { const end = performance.now() + 1500; while (performance.now() < end); put("field"); }, 0); } else put(o); if (o != "late" && o != "frame") setTimeout(say, 50); };
$("own").addEventListener("keydown", (e) => { if (e.altKey && e.key.startsWith("Arrow")) { taken++; e.preventDefault(); } });
addEventListener("keydown", (e) => { if (e.key == "Pause") { e.preventDefault(); setTimeout(say, 0); } }); addEventListener("mousedown", (e) => { press = [e.clientX, e.clientY]; setTimeout(say, 0); });
addEventListener("message", (e) => { inner = e.data; say(); }); addEventListener("pageshow", () => setTimeout(say, 0));
</script></body></html>"""
FRAME = r"""<!DOCTYPE html><body style="margin: 0"><input id="f"><script>const f = document.getElementById("f"), say = () => parent.postMessage([f.selectionStart, f.selectionEnd], "*");
addEventListener("message", () => { f.value = "TEXT"; f.focus(); f.setSelectionRange(99, 99); say(); }); addEventListener("keydown", (e) => { if (e.key == "Pause") { e.preventDefault(); setTimeout(say, 0); } });</script>"""


class Pages(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass
    def answer(s, d, kind="text/html; charset=utf-8"): s.send_response(200); s.send_header("Content-Type", kind); s.send_header("Content-Length", str(len(d))); s.end_headers(); s.wfile.write(d)

    def do_GET(s):
        name = s.path[1:]; asked.append(name)
        if name == "frame": s.answer(FRAME.replace("TEXT", TEXT).encode())
        elif name in ("first", "middle", "wide", "last") or name.startswith("at-"): s.answer(PAGE.replace("NAME", name).replace("TEXT", TEXT).replace("FRAME", f"http://localhost:{s.server.server_port}/frame").replace("WIDE", "4000" if name == "wide" else "10").encode())
        else: s.send_error(404)

    def do_POST(s):
        global state, order
        d = json.loads(s.rfile.read(int(s.headers["Content-Length"]))); o, order = order, ""; s.answer(o.encode(), "text/plain")
        if d["time"] >= state.get("time", 0): state = d


def ok(good, what):
    global bad
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good


def until(what, seconds=20):
    end = time.time() + seconds * LONG
    while time.time() < end:
        if what(): return True
        time.sleep(.05)
    return False


def send(name, on):   # (nothing is typed once the Browser has ended: something else would get it)
    if p.poll() is not None: ok(False, "the Browser is still there"); raise SystemExit(1)
    t.XTestFakeKeyEvent(d, x.XKeysymToKeycode(d, ctypes.c_ulong(x.XStringToKeysym(name.encode()))), on, now); x.XSync(d, 0); time.sleep(.01)


def key(what):
    k = what.split("+")
    for a in k: send(a, 1)
    for a in reversed(k): send(a, 0)


def ask():
    n = state["time"]; key("Pause")
    if not until(lambda: state["time"] > n): ok(False, "the page answers"); raise SystemExit(1)
    return state


def put(where):   # the page puts its cursor there
    global order
    order = where; ask(); until(lambda: not order); time.sleep(.3 * LONG); ask()


def goes(what, to, why):   # these keys lead to that page
    was = state["page"]; key(what); good = until(lambda: state["page"] == to, 10); time.sleep(.4 * LONG); ok(good, why if good else f"{why}: from {was} it's {state['page']}"); return good


def middle():   # at the page in the middle, with one before and one after it
    if state["page"] == "first": key(C + "bracketright")
    elif state["page"] == "last": key(C + "bracketleft")
    if not until(lambda: state["page"] == "middle", 10): ok(False, f"the page in the middle comes: {state['page']}"); raise SystemExit(1)
    time.sleep(.4 * LONG)


def address(a):
    key(C + "l"); time.sleep(.3 * LONG)
    for c in a: key({":": "Shift_L+semicolon", "/": "slash", ".": "period", "-": "minus"}.get(c, c))


O, C, S = "Alt_L+", "Super_L+", "Shift_L+"; d = None
if not B and subprocess.run(["pkg-config", "--exists", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0"]).returncode: print("needs WebKitGTK's headers"); sys.exit(2)
try:
    env = dict(os.environ, HOME=H, XDG_CONFIG_HOME=H + "/.config", XDG_CACHE_HOME=H + "/.cache", XDG_DATA_HOME=H + "/.local/share")
    if not B:
        flags = lambda *k: subprocess.run(["pkg-config", "--cflags", "--libs", *k], capture_output=True, text=True, check=True).stdout.split(); B = T + "/g4-browser"; open(T + "/stand-in.c", "w").write(STAND_IN)
        subprocess.run(["gcc", "-O1", "-w", f"-I{ROOT}/browser", "-o", B, f"{ROOT}/browser/g4-browser.c", f"{ROOT}/browser/reader.c", *flags("webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0", "x11"), "-lm"], check=True)
        for o, c in (("libg4-appearance.so", f"{ROOT}/apps/settings/appearance-module.c"), ("stand-in.so", T + "/stand-in.c")): subprocess.run(["gcc", "-O1", "-w", "-fPIC", "-shared", "-o", f"{T}/{o}", c, *flags("gtk+-3.0"), "-ldl"], check=True)
        env.update(GTK_MODULES=T + "/libg4-appearance.so", LD_PRELOAD=T + "/stand-in.so")
    x, t = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6"); x.XOpenDisplay.restype = ctypes.c_void_p; x.XStringToKeysym.restype = ctypes.c_ulong; d = ctypes.c_void_p(x.XOpenDisplay(None)); now = ctypes.c_ulong(0)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); threading.Thread(target=server.serve_forever, daemon=True).start(); here = f"http://127.0.0.1:{server.server_port}/"
    p = subprocess.Popen([B, here + "first"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if not until(lambda: state, 120): ok(False, "the page came"); raise SystemExit(1)
    time.sleep(1.5 * LONG); t.XTestFakeMotionEvent(d, -1, x.XDisplayWidth(d, 0) * 5 // 8, x.XDisplayHeight(d, 0) // 2, now)   # (beside all there is on the page)
    for on in (1, 0): t.XTestFakeButtonEvent(d, 1, on, now); x.XSync(d, 0)
    if not until(lambda: state["press"]): ok(False, "a click arrives"); raise SystemExit(1)
    for name in ("middle", "last"):
        address(here + name); key("Return")
        if not until(lambda: state["page"] == name): ok(False, f"the page {name} comes"); raise SystemExit(1)
        time.sleep(.5 * LONG)

    for i, name in (("field", "a field"), ("search", "a search field"), ("lines", "a field of several lines"), ("editor", "an editor"), ("frame", "a field in a frame of another site"), ("open", "a field in a shadow tree"), ("closed", "a field in a closed one"), ("inside", "an editor in a shadow tree")):
        middle(); put(i); got = [state["caret"]]
        for k in ("Left", "Left", "Right", S + "Left"): key((S + O + "Left") if k.startswith(S) else O + k); time.sleep(.15 * LONG); got.append(ask()["caret"])
        good = got[:3] == [[13, 13], [8, 8], [4, 4]] and got[3] in ([7, 7], [8, 8]) and got[4] == [4, got[3][0]] and state["page"] == "middle"; ok(good, f"{name}: Option goes a word along, and Shift selects it" if good else f"{name}: {got}, page {state['page']}")
    middle(); put("field")
    for n in range(4): key(O + "Left")
    time.sleep(.5 * LONG); s = ask(); ok(s["page"] == "middle" and s["caret"] == [0, 0], f"at the text's beginning Option-Left stays there: {s['page']} {s['caret']}")
    put("late"); key(O + "Left"); time.sleep(2 * LONG); s = ask(); ok(s["page"] == "middle" and s["caret"] == [8, 8], f"a page that's busy, and puts the cursor into a field meanwhile, has the key for its text: {s['page']} {s['caret']}")
    put("own"); n = state["taken"]; key(O + "Left"); key(O + "Right"); time.sleep(.5 * LONG); s = ask(); ok(s["page"] == "middle" and s["taken"] == n + 2, f"a page's script that takes the key keeps it: {s['page']} {s['taken'] - n}")

    for i, name, engine in (("nothing", "nothing in particular", 0), ("readonly", "a field that's only to be read", 0), ("button", "a button", 0), ("check", "a checkbox", 0), ("radio", "a radio button", 1), ("slider", "a slider", 1), ("date", "a date", 1), ("menu", "a menu", 1)):
        if engine and not ours: print(f"   our engine: {name}", flush=True); continue
        for k, to in (("Left", "first"), ("Right", "last")): middle(); put(i); was = state["choices"]; goes(O + k, to, f"{name}: Option-{k} goes to the page {'before' if k == 'Left' else 'after'}")
        middle(); s = ask(); ok(s["choices"] == was, f"{name}: and changes nothing" if s["choices"] == was else f"{name}: {was} has become {s['choices']}")
    middle(); put("field"); goes(C + "bracketleft", "first", "Command-[ goes to the page before, from a field too"); goes(C + "bracketright", "middle", "Command-] to the one after")
    key(C + "l"); time.sleep(.3 * LONG); goes(C + "bracketleft", "first", "and from the address box"); middle()
    address(here + "at-two"); key(O + "Left"); key("x"); key("Return"); until(lambda: any(a.startswith("at-") for a in asked)); got = [a for a in asked if a.startswith("at-")]; ok(got[:1] == ["at-xtwo"], f"in the address box Option-Left goes a word back: {got}"); time.sleep(1 * LONG)
    if ours:
        address(here + "wide"); key("Return"); until(lambda: state["page"] == "wide"); time.sleep(.5 * LONG); was = "at-xtwo"; put("scroll"); goes(O + "Left", was, "a page wider than the window: Option-Left goes back, and doesn't scroll")
    else: print("   our engine: a page wider than the window", flush=True)
    p.terminate()
finally:
    if d:
        for k in ("Shift_L", "Alt_L", "Super_L"): t.XTestFakeKeyEvent(d, x.XKeysymToKeycode(d, ctypes.c_ulong(x.XStringToKeysym(k.encode()))), 0, ctypes.c_ulong(0))
        x.XSync(d, 0)
    try: p.wait(5)
    except (NameError, subprocess.TimeoutExpired): pass
    try: p.kill()
    except NameError: pass
    for n in range(3): shutil.rmtree(T, ignore_errors=True); time.sleep(1)   # (WebKit's network process outlives the window for a moment, and still writes)
print(f"{bad} FAILED" if bad else "ALL PASSED" if ours else "ALL PASSED, but for what needs our engine"); sys.exit(1 if bad else 0 if ours else 77)
