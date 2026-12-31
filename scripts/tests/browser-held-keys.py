#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A page stops when an arrow or page key is let go, also one that takes longer to draw than the key to repeat (our engine's patch 0292), and so does deleting (0293); the page's repeats end when the key does (0303, 0304), and none of them is a new press (0305).

  browser-held-keys.py               with a Browser built here from browser/g4-browser.c, on this computer's own WebKitGTK; needs Xvfb and a compiler
  BROWSER=PATH browser-held-keys.py  with that one, on the X server and the message bus there are (for a G4's own Browser and engine)
  SLOW=150,0,page,keys               how long the page takes for a picture after a key, in ms; "page": a long page with shadows and colours, no time added; "keys": 100 ms in its script for each key
  ONLY=letter                        only the rounds with this word in their name

A key is held for HOLD s (2) and repeats every 40 ms, as on G4 Linux. WebKit kept all repeats and gave the page one a picture, so a slow page went on for a long time after the key was let go: the rounds
at 150 ms fail on a WebKit without the patch (2.54.5 too). Now two steps at most come after that (with 0304 those that have been sent are called back too), and more of them than pictures while it's held. A letter that's held arrives as often as before.
ONLY=moment lets a key go at ROUNDS (24) different moments; ONLY=turns has two keys by turns, a key pressed again at once, Shift let go first, and the focus gone to a frame meanwhile: every key pressed and
every key let go gets to the page once and in its order, whatever is left out.
ONLY=other: while a key is held another one is pressed or let go, and none of the first one's repeats counts as a new press; and one that's pressed again counts as that if its end went elsewhere: to the address box, or to a menu. Its first three rounds fail on a WebKit without 0305."""
import ctypes, http.server, json, os, shutil, signal, subprocess, sys, tempfile, threading, time
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); B = os.environ.get("BROWSER"); LONG = float(os.environ.get("LONG", 1)); HOLD = float(os.environ.get("HOLD", 2)); EVERY = .04
if not B and not os.environ.get("HELD_TEST"):
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, HELD_TEST="1")).returncode)
T = tempfile.mkdtemp(prefix="held-", dir=os.environ.get("TMPDIR", "/var/tmp")); H = T + "/home"; os.makedirs(H); state = {}; bad = looked = 0; pages = 0; to = ""

PAGE = """<!DOCTYPE html><html><head><title>held</title><style>body { margin: 0; font: 16px/20px serif } #top { position: fixed; top: 0; left: 0; right: 0; height: 90px; background: #fff } #f, #e { font: 16px/30px monospace; width: 900px; height: 30px; border: 0; padding: 0;
margin: 0; display: block; outline: none; white-space: pre } #all { padding: 100px 40px } #all.dear p { margin: 12px; padding: 12px; border-radius: 9px; box-shadow: 0 3px 14px #0006; background: linear-gradient(#fff, #dde6f4); text-shadow: 0 1px 2px #9ab }
#all p { margin: 0; padding: 10px }</style></head><body><div id="top"><input id="f"><div id="e" contenteditable="true"></div><select id="s"><option>a<option>b</select></div><div id="all"></div><script>
const $ = (id) => document.getElementById(id), slow = %s, dear = %d, page = %d, go = "%s", frame = "%s", log = []; let turn = 0, answers = 0, asked = false, left = 5;
const words = "The mountains in the west were white until noon, and the road along the lake was empty but for two dogs and a cart. ";
let all = ""; for (let i = 0; i < 700; i++) all += "<p>" + i + " " + words.repeat(1 + i %% 4) + "</p>"; $("all").innerHTML = all; if (slow === null) $("all").className = "dear";
const text = "0123456789".repeat(8); $("f").value = text; $("e").textContent = text;
const where = () => { const a = document.activeElement; return a == $("f") ? a.selectionStart : a == $("e") ? getSelection().focusOffset : scrollY; };
const say = () => fetch("/say", { method: "POST", body: JSON.stringify({ page, turn: ++turn, answers, log, y: scrollY, end: document.documentElement.scrollHeight - innerHeight, focus: document.activeElement.id, where: where(), field: $("f").value, text: $("e").textContent }) }).then((r) => r.text()).then((to) => { if (to) location = to; });
const busy = (ms) => { const end = performance.now() + ms; while (performance.now() < end); };
const picture = () => { asked = false; busy(slow); log.push(["picture", Date.now(), where()]); };
addEventListener("keydown", (e) => { log.push(["down", Date.now(), where(), e.key, e.repeat]); if (!asked) { asked = true; requestAnimationFrame(picture); } if ((go || frame) && e.repeat && !--left) { if (go) location = go; else $("in").contentWindow.focus(); } if (e.key != "Pause") busy(dear); }, true);
for (const k of ["keyup", "mousedown"]) addEventListener(k, (e) => { log.push([k, Date.now(), where(), e.key, [e.clientX, e.clientY]]); if (k == "mousedown") setTimeout(say, 0); }, true);
addEventListener("keydown", (e) => { if (e.key == "Pause") { e.preventDefault(); answers++; setTimeout(say, 0); } });
addEventListener("message", (e) => { const [what, key, repeat] = e.data; log.push([what, Date.now(), where(), key, repeat]); if (what == "down" && key == "Pause") { answers++; setTimeout(say, 0); } });
if (frame) { $("e").insertAdjacentHTML("afterend", '<iframe id="in" src="' + frame + '" style="position: absolute; top: 0; right: 0; width: 90px; height: 60px"></iframe>'); $("in").onload = () => setTimeout(say, 0); }
else addEventListener("load", () => setTimeout(say, 0));
</script></body></html>"""
FRAME = """<!DOCTYPE html><body><script>for (const [k, what] of [["keydown", "down"], ["keyup", "keyup"]]) addEventListener(k, (e) => { e.preventDefault(); parent.postMessage([what, e.key, e.repeat], "*"); });</script>"""


class Pages(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass

    def do_GET(s):
        global pages
        slow, _, go = s.path[1:].partition("-"); other = f"http://localhost:{s.server.server_port}/"
        if slow not in ("page", "keys", "frame") and not slow.isdigit(): s.send_error(404); return
        if slow == "frame": d = FRAME.encode()
        else: pages += 1; d = (PAGE % ({"page": "null", "keys": 0}.get(slow, slow), 100 * (slow == "keys"), pages, other + slow if go == "go" else "", other + "frame" if go == "frame" else "")).encode()
        s.send_response(200); s.send_header("Content-Type", "text/html; charset=utf-8"); s.send_header("Content-Length", str(len(d))); s.send_header("Cache-Control", "no-store"); s.end_headers(); s.wfile.write(d)

    def do_POST(s):
        global state, to
        d = json.loads(s.rfile.read(int(s.headers["Content-Length"]))); a, to = to.encode(), ""; s.send_response(200); s.send_header("Content-Length", str(len(a))); s.end_headers(); s.wfile.write(a)
        if (d["page"], d["turn"]) > (state.get("page", 0), state.get("turn", 0)): state = d


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1


def until(what, seconds=30):
    end = time.time() + seconds * LONG
    while time.time() < end:
        if what(): return True
        time.sleep(.05)
    return False


def there():   # (nothing is typed or clicked once the Browser has ended: something else would get it)
    if p.poll() is not None: ok(False, "the Browser is still there"); raise SystemExit(1)


def send(name, on): there(); t.XTestFakeKeyEvent(d, x.XKeysymToKeycode(d, ctypes.c_ulong(x.XStringToKeysym(name.encode()))), on, now); x.XSync(d, 0)
def key(name, *held):
    for k in [*held, name]: send(k, 1)
    for k in [name, *held]: send(k, 0)


def ask():   # what the page says when it has dealt with all keys before this one
    n = (state["page"], state["answers"]); key("Pause")
    if not until(lambda: (state["page"], state["answers"]) > n, 60): ok(False, "the page answers"); raise SystemExit(1)
    return state


def click(a, b): there(); t.XTestFakeMotionEvent(d, -1, int(a), int(b), now); t.XTestFakeButtonEvent(d, 1, 1, now); t.XTestFakeButtonEvent(d, 1, 0, now); x.XSync(d, 0)
def fresh(path, *first):   # that page, with these keys first
    global to
    n = pages; to = f"http://127.0.0.1:{server.server_port}/{path}"; key("Pause")
    if not until(lambda: state.get("page", 0) > n, 60): ok(False, f"the page {path} comes"); raise SystemExit(1)
    time.sleep(.5 * LONG)
    for k in first: key(*k) if isinstance(k, tuple) else click(*k); time.sleep(.3 * LONG)
    ask()


def hold(name, during=None):   # held for .3 s and then for HOLD, in which the X server repeats it; about how often that is, and when it was let go by the page's clock
    begin = time.time(); send(name, 1); time.sleep(.3 + HOLD / 3); (during or (lambda: None))(); time.sleep(max(0, begin + .3 + HOLD - time.time())); end = time.time(); send(name, 0)
    return 1 + int((end - begin - .3) / EVERY), end * 1000


def held(what, slow, name, first, even=True):   # even: each step goes as far as the others
    if os.environ.get("ONLY", "") not in what: return
    fresh(slow, *first); begin = len(state["log"]) if state else 0; was = state["where"]; n, end = hold(name); time.sleep(3 if LONG == 1 else 6); log = ask()["log"][begin:]
    downs = [e for e in log if e[0] == "down" and e[3] != "Pause"]; pictures = [e for e in log if e[0] == "picture"]; after = sum(e[1] > end + 5 for e in downs); shown = sum(e[1] <= end for e in pictures); far = max(abs(state["where"] - was), *(abs(80 - len(state[k])) for k in ("field", "text"))); even = not even or bool(downs and far and far % len(downs) == 0)
    at = [e[2] for e in log if e[1] <= end + 5]; print(f"      {what}, {slow}: sent some {n}, held {len(downs) - after}, after {after}; pictures {shown}, after {len(pictures) - shown}; moved {far:.0f}, after the key {abs(state['where'] - at[-1]) if at else 0:.0f}", flush=True)
    good = after <= 2 and even and sum(e[0] == "keyup" and e[3] == downs[0][3] for e in log) == 1; ok(good, f"{what}, {slow}: it stops with the key" if good else f"{what}, {slow}: {after} steps after the key was let go; it moved by {far:.0f} with {len(downs)} steps")
    if slow == "150": ok(len(downs) - after >= 1.5 * shown, f"{what}, {slow}: {len(downs) - after} steps in {shown} pictures while it was held")


def keys(begin): return [e for e in ask()["log"][begin:] if e[0] in ("down", "keyup") and e[3] != "Pause"]
def moments(slow, rounds):   # the same key, let go at that many moments of the page's work; how many steps come afterwards
    fresh(slow, body); late = []; whole = True
    for i in range(rounds):
        name, shown = (("Down", "ArrowDown"), ("Up", "ArrowUp"))[i % 2]; begin = len(ask()["log"]); send(name, 1); time.sleep(.8 + .4 * (i * 7 % rounds) / rounds); end = time.time() * 1000; send(name, 0); time.sleep(1 * LONG); log = keys(begin)
        late.append(sum(e[0] == "down" and e[1] > end + 5 for e in log)); whole = whole and [e[0] for e in log].count("keyup") == 1 and log[-1][0] == "keyup" and not log[0][4] and all(e[4] and e[3] == shown for e in log[1:-1])
    print(f"      let go at {rounds} moments, {slow}: steps after the key", " ".join(map(str, late)), flush=True); ok(max(late) <= 2, f"let go at {rounds} moments, {slow}: {max(late)} steps at most after the key, {sum(late)} in all"); ok(whole, f"{slow}: one press, its repeats and one end in each of them")


def turns(slow):
    def order(what, *want):   # presses and ends as they came, with the repeats taken together
        log = keys(begin); got = [f"{e[0]} {e[3]}" for i, e in enumerate(log) if not i or e[0] == "keyup" or [log[i - 1][0], log[i - 1][3]] != [e[0], e[3]] or not e[4]]
        ok(got in map(list, want), f"{what}, {slow}: " + ", ".join(got) + f" ({sum(e[0] == 'down' and bool(e[4]) for e in log)} repeats)")
    D, U = ("down ArrowDown", "keyup ArrowDown"), ("down ArrowUp", "keyup ArrowUp"); fresh(slow, body); begin = len(state["log"])
    for name, on, wait in (("Down", 1, 1), ("Up", 1, .7), ("Down", 0, .5), ("Up", 0, 1)): send(name, on); time.sleep(wait)
    order("two keys by turns", (D[0], U[0], D[1], U[0], U[1]), (D[0], U[0], D[1], U[1])); begin = len(state["log"])   # (without 0305 WebKit takes a key for pressed again when another one is let go)
    send("Down", 1); time.sleep(1)
    for on in (0, 1, 0, 1, 0): send("Down", on); time.sleep(.004)
    time.sleep(1); order("pressed twice more at once", D * 3); begin = len(state["log"])
    for name, on, wait in (("Shift_L", 1, .1), ("Down", 1, 1), ("Shift_L", 0, .5), ("Down", 0, 1)): send(name, on); time.sleep(wait)
    order("Shift let go first", ("down Shift", D[0], "keyup Shift", D[0], D[1]), ("down Shift", D[0], "keyup Shift", D[1])); fresh(slow + "-frame", body); begin = len(state["log"]); hold("Down"); time.sleep(1); order("the focus goes to a frame", D, (D[0], D[0], D[1]))


def repeats(after): x.XkbSetAutoRepeatRate(d, 0x100, int(after), int(EVERY * 1000)); x.XSync(d, 0)
def other():   # "x+" is a press, "x~" its repeats, "x-" its end
    repeats(300 * LONG)   # (three of the rounds let go before a key repeats)
    def of(what, want, *steps, only=""):   # want: one or more, with | between; only: just this key
        fresh("0", *steps[0]); begin = len(state["log"]); steps = steps[1:]
        for name, on, wait in steps: (send(name, on) if name else on()); time.sleep(wait * LONG)
        got = []
        for e in keys(begin):
            e = {" ": "space"}.get(e[3], e[3]) + ("-" if e[0] == "keyup" else "~" if e[4] else "+")
            if e.startswith(only) and (e[-1] != "~" or got[-1:] != [e]): got.append(e)
        ok(got in [w.split() for w in want.split("|")], f"{what}: " + " ".join(got))
    of("an arrow is held, and Shift let go", "Shift+ ArrowDown+ ArrowDown~ Shift- ArrowDown~ ArrowDown-", [body], ("Shift_L", 1, .1), ("Down", 1, .8), ("Shift_L", 0, .6), ("Down", 0, .3))
    of("Shift is pressed and let go meanwhile", "ArrowDown+ ArrowDown~ Shift+ ArrowDown~ Shift- ArrowDown~ ArrowDown-", [body], ("Down", 1, .8), ("Shift_L", 1, .6), ("Shift_L", 0, .6), ("Down", 0, .3))
    of("a letter is held, and the one before let go", "b+ a+ b- a~ a-", [field], ("b", 1, .06), ("a", 1, .06), ("b", 0, .8), ("a", 0, .3))
    of("a key's end goes to the address box", "ArrowDown+ Control+ ArrowDown+ ArrowDown-", [body], ("Down", 1, .1), ("Control_L", 1, .05), ("l", 1, .1), ("l", 0, .05), ("Control_L", 0, .05), ("Down", 0, .3), (None, lambda: click(*body), .3), ("Down", 1, .1), ("Down", 0, .3))
    of("a key is held over a menu that it opens, and closes, and opens", "space+ space~ | space+ space~ space-", [editor, ("Tab",)], ("space", 1, .9), ("space", 0, .3), ("Escape", 1, .1), ("Escape", 0, .3), only="space")
    of("a key's end goes to a menu", "space+ Escape- space+ Escape-", [editor, ("Tab",)], ("space", 1, .2), ("space", 0, .3), ("Escape", 1, .1), ("Escape", 0, .4), ("space", 1, .2), ("space", 0, .3), ("Escape", 1, .1), ("Escape", 0, .4)); repeats(300)


if not B and subprocess.run(["pkg-config", "--exists", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0"]).returncode: print("needs WebKitGTK's headers"); sys.exit(2)
delay, interval = ctypes.c_uint(0), ctypes.c_uint(0); d = None
try:
    if not B:
        B = T + "/g4-browser"; flags = subprocess.run(["pkg-config", "--cflags", "--libs", "webkit2gtk-4.1", "libsoup-3.0", "libxml-2.0", "gtk+-3.0", "x11"], capture_output=True, text=True, check=True).stdout.split()
        subprocess.run(["gcc", "-O1", "-w", f"-I{ROOT}/browser", "-o", B, f"{ROOT}/browser/g4-browser.c", f"{ROOT}/browser/reader.c", *flags, "-lm"], check=True)
    x, t = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6"); x.XOpenDisplay.restype = ctypes.c_void_p; x.XStringToKeysym.restype = ctypes.c_ulong; d = ctypes.c_void_p(x.XOpenDisplay(None)); now = ctypes.c_ulong(0)
    x.XkbGetAutoRepeatRate(d, 0x100, ctypes.byref(delay), ctypes.byref(interval)); repeats(300)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages); threading.Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ, HOME=H, XDG_CONFIG_HOME=H + "/.config", XDG_CACHE_HOME=H + "/.cache", XDG_DATA_HOME=H + "/.local/share")
    p = subprocess.Popen([B, f"http://127.0.0.1:{server.server_port}/0"], env=env, stdout=subprocess.DEVNULL, stderr=open(os.environ.get("ERR", "/dev/null"), "w"))
    ok(until(lambda: state, 120), "the page came"); time.sleep(1.5 * LONG); w, h = x.XDisplayWidth(d, 0) // 2, x.XDisplayHeight(d, 0) // 2
    looked = 0   # (that alone is no test of a key)
    click(w, h); pressed = lambda: [e for e in state["log"] if e[0] == "mousedown"]
    if not until(pressed): ok(False, "a click arrives"); raise SystemExit(1)
    at = [w - pressed()[0][4][0], h - pressed()[0][4][1]]; body, field, editor = [w, h], [at[0] + 300, at[1] + 15], [at[0] + 300, at[1] + 45]

    for slow in os.environ.get("SLOW", "150,0,page,keys").split(","):
        held("Down", slow, "Down", [body]); held("Up", slow, "Up", [body, ("End",)]); held("Page Down", slow, "Next", [body], False)
        held("Right in a field", slow, "Right", [field, ("Home",)]); held("Right in an editor", slow, "Right", [editor, ("Home",)])
        held("Backspace in a field", slow, "BackSpace", [field, ("End",)]); held("Delete in a field", slow, "Delete", [field, ("Home",)]); held("Backspace in an editor", slow, "BackSpace", [editor, ("End",)])
    if os.environ.get("ONLY", "letter") in "letter":
        fresh("150", field, ("Home",)); n, _ = hold("a"); got = ask()["field"].count("a"); ok(abs(got - n) < 6, f"a letter sent some {n} times arrives {got} times")
    if os.environ.get("ONLY", "order") in "order":
        fresh("150", field, ("Home",)); [key(k) for k in ("a", "b", "c", "Left", "d")]; got = ask()["field"][:6]; ok(got == "abdc01", f"abc, arrow, d: {got}")
        fresh("150", field, ("Home",)); hold("Right"); key("x"); s = ask(); n = sum(e[0] == "down" and e[3] == "ArrowRight" for e in s["log"]); got = s["field"].find("x"); ok(got == n, f"a letter right after a held arrow is where that stopped: at {got} after {n} steps")
        fresh("150", body); hold("Down", lambda: click(at[0] + 300, at[1] + 15)); s = ask(); k = [e[0] for e in s["log"] if e[0] != "picture" and e[3] != "Pause"]; ok("mousedown" in k[k.index("down"):] and s["focus"] == "f" and k[-1] == "keyup", "a click while a key is held arrives")
    for slow in os.environ.get("SLOW", "150,page,keys").split(","):
        if os.environ.get("ONLY", "moment") in "moment": moments(slow, int(os.environ.get("ROUNDS", 24)))
        if os.environ.get("ONLY", "turns") in "turns": turns(slow)
    if os.environ.get("ONLY", "other") in "other": other()
    if os.environ.get("ONLY", "page") in "page":
        n = pages; fresh("150-go", body); hold("Down"); ok(until(lambda: state["page"] >= n + 2, 60), "a key is held while the page goes over to another site's"); time.sleep(1.5 * LONG); click(*body); y = ask()["y"]; key("Down"); ok(ask()["y"] > y, "there the key goes on working")

        def of(c, what):   # (a process can end meanwhile)
            try: return open(f"/proc/{c}/{what}").read()
            except OSError: return ""
        def children(q): return [c for c in os.listdir("/proc") if c.isdigit() and of(c, "stat").rpartition(")")[2].split()[1:2] == [str(q)]]
        def web(q): return [int(c) for r in children(q) for c in [r, *web(r)] if "WebKitWebProcess" in of(c, "cmdline")]
        fresh("150", body); gone = web(p.pid); n = pages; hold("Down", lambda: [os.kill(c, signal.SIGKILL) for c in gone]); time.sleep(1 * LONG)
        if pages == n: key("r", "Control_L")
        ok(gone and until(lambda: state["page"] > n, 60), "the page's process ends while a key is held, and the page comes again"); time.sleep(1.5 * LONG); click(*body); y = ask()["y"]; key("Down"); ok(ask()["y"] > y, "there the key works")
    p.terminate()
finally:
    if d and delay.value: x.XkbSetAutoRepeatRate(d, 0x100, delay, interval); x.XSync(d, 0)
    try: p.kill()
    except NameError: pass
    for n in range(3): shutil.rmtree(T, ignore_errors=True); time.sleep(1)   # (WebKit's network process outlives the window for a moment, and still writes)
print("NOTHING TESTED: no case has that name" if not looked else "ALL PASSED" if not bad else f"{bad} FAILED"); sys.exit(bool(bad) if looked else 2)
