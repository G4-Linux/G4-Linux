#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Who has the keyboard in the Browser: the page, when it was opened with an address or by a link from another program;
the address field, in a window or a tab without one, and as long as somebody types there. On a virtual screen, with
real keys; the pages tell this program where they're scrolled to and what was typed into them. Run in the build VM:

  browser-keyboard.py     about a minute; needs xvfb-run, xdotool, a compiler and WebKitGTK's files

(A tab that sleeps wakes only when it comes to the front. So for the page that finishes behind somebody's back, a tab
behind that is still loading stands in.)
"""
import http.server, os, shutil, subprocess, sys, tempfile, threading, time, urllib.parse
if not os.environ.get("KEYBOARD_SCREEN"):
    os.environ["KEYBOARD_SCREEN"] = "1"
    os.execvp("xvfb-run", ["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, __file__, *sys.argv[1:]])
src = os.path.realpath(os.path.dirname(os.path.abspath(__file__)) + "/../../browser")
T = tempfile.mkdtemp(prefix="keyboard-", dir=os.environ.get("TMPDIR", "/var/tmp")); bad = looked = 0
place, field, loads, done, browser = {}, {}, [], set(), None; go_on = threading.Event()


class H(http.server.BaseHTTPRequestHandler):
    def do_GET(s):
        name, _, rest = s.path[1:].partition("?"); a = [urllib.parse.unquote(x) for x in rest.split("&")]; body = b""
        if name == "at": place[a[0]] = float(a[1])
        elif name == "typed": field[a[0]] = a[1]
        elif name == "done": done.add(a[0])
        elif name != "favicon.ico":
            loads.append(name)
            if name.startswith("slow"): go_on.wait(120)
            body = ("<!DOCTYPE html><meta charset=utf-8><title>page %s</title><h1>%s</h1>%s<div style='height:9000px'>long</div><script>var p = '%s';"
                    "onscroll = function () { fetch('/at?' + p + '&' + scrollY) }; onload = function () { fetch('/done?' + p) };"
                    "oninput = function (e) { fetch('/typed?' + p + '&' + encodeURIComponent(e.target.value)) }</script>" % (
                        name, name, "<input autofocus>" if name.startswith("form") else "", name)).encode()
        s.send_response(200); s.send_header("Content-Type", "text/html"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)

    def log_message(s, *a): pass


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1


def until(what, seconds=60):
    end = time.time() + seconds
    while time.time() < end:
        if what(): return True
        time.sleep(.1)
    return False


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()
def key(*k): x("key", *k); time.sleep(.5)
def words(text): x("type", "--delay", "40", text); time.sleep(.3)
def run(*pages): return subprocess.Popen([T + "/g4-browser", *["%s/%s" % (site, p) for p in pages]], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def start(*pages, wait=None):
    global browser
    place.clear(); field.clear(); done.clear(); loads.clear(); go_on.clear()
    env.update(HOME=tempfile.mkdtemp(dir=T)); browser = run(*pages); found = []
    until(lambda: found.append(x("search", "--onlyvisible", "--class", "browser").split("\n")[-1]) or found[-1]); time.sleep(1); x("windowfocus", found[-1])
    if wait: ok(until(lambda: wait in done), "(the page is there)")
    time.sleep(1.5)


def end(): browser.terminate(); browser.wait(20)


def scrolls(page):       # Page Down, then the space bar: both only if the page has the keyboard
    key("Page_Down"); first = until(lambda: place.get(page, 0) > 100, 8); at = place.get(page, 0); key("space")
    return first and until(lambda: place.get(page, 0) > at + 100, 8)


try:
    flags = subprocess.run("pkg-config --cflags --libs webkit2gtk-4.1 libxml-2.0", shell=True, capture_output=True, text=True).stdout.split()
    subprocess.run(["cc", "-O1", "-w", "-I", src, "-o", T + "/g4-browser", src + "/g4-browser.c", src + "/reader.c", *flags, "-lm"], check=True)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start()
    site = "http://127.0.0.1:%d" % server.server_port; here = "localhost:%d" % server.server_port     # (typed without "http://", and only this name isn't taken for https)
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}; env.update(WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", GTK_A11Y="none", NO_AT_BRIDGE="1")

    print("-- started with an address", flush=True); start("one", wait="one"); ok(scrolls("one"), "Page Down and the space bar scroll the page")
    print("-- a link from another program, the Browser open", flush=True); run("two").wait(30); ok(until(lambda: "two" in done), "(it opens in the same window)"); time.sleep(1); ok(scrolls("two"), "they scroll the new page")
    key("ctrl+l"); words("half an addr"); run("three").wait(30); until(lambda: "three" in done); time.sleep(1); ok(scrolls("three"), "and the same with something left in the address field")
    print("-- a new empty tab", flush=True); key("ctrl+t"); time.sleep(1); words(here + "/four"); key("Return"); ok(until(lambda: "four" in loads, 15), "what's typed goes into the address field"); until(lambda: "four" in done); time.sleep(1); ok(scrolls("four"), "and after Return the page has the keyboard"); end()

    print("-- started without an address", flush=True); start(); words(here + "/five"); key("Return"); ok(until(lambda: "five" in loads, 15), "what's typed goes into the address field"); end()

    print("-- somebody types an address while the page in front is loading", flush=True); start("slow"); until(lambda: "slow" in loads); key("ctrl+l"); words(here + "/si"); go_on.set(); ok(until(lambda: "slow" in done), "(it has loaded)")
    time.sleep(1.5); words("x"); key("Return"); ok(until(lambda: "six" in loads, 15), "the keyboard stays in the address field, and so does what was typed"); end()

    print("-- somebody types an address while a tab behind is loading", flush=True); start("front", "slow-behind", wait="front"); ok(until(lambda: "slow-behind" in loads), "(it has begun)"); key("ctrl+l"); words(here + "/se"); go_on.set()
    ok(until(lambda: "slow-behind" in done), "(it has loaded)"); time.sleep(1.5); words("ven"); key("Return"); ok(until(lambda: "seven" in loads, 15), "the keyboard stays in the address field, and so does what was typed"); end()

    print("-- a page with a field that takes the keyboard itself", flush=True); start("form", wait="form"); words("a b"); ok(until(lambda: field.get("form") == "a b", 10), "started with it: what's typed goes into the field")
    run("form-two").wait(30); until(lambda: "form-two" in done); time.sleep(1); words("c d"); ok(until(lambda: field.get("form-two") == "c d", 10), "a link to it from another program: the same"); end()
finally:
    if browser and browser.poll() is None: browser.kill()
    shutil.rmtree(T, ignore_errors=True)
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
