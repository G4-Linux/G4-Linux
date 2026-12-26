#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Tabs in the background load one after another (browser/tabsleep.h).
A Browser that takes the memory and the processors' free time from files of this test's, on a virtual screen, with real
keys and clicks. The pages tell this program every half second that they're alive. Run in the build VM:

  browser-tabs-sleep.py [PART...]        PART: order stuck busy link wait; none: all of them (6 minutes)
Needs xvfb-run, xdotool, a compiler and WebKitGTK's files.
"""
import http.server, os, shutil, subprocess, sys, tempfile, threading, time
sys.dont_write_bytecode = True
if not os.environ.get("TABS_SCREEN"):
    os.environ["TABS_SCREEN"] = "1"
    os.execvp("xvfb-run", ["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, __file__, *sys.argv[1:]])
src = os.path.dirname(os.path.abspath(__file__)) + "/../../browser"
T = tempfile.mkdtemp(prefix="tabs-sleep-", dir=os.environ.get("TMPDIR", "/var/tmp")); bad = 0
seen, loads, asked, sent = {}, {}, {}, {}
go_on = threading.Event()
INSIDE = {"link": "<a href=/behind style='position:fixed;inset:0'>behind</a>"}


class H(http.server.BaseHTTPRequestHandler):
    def answer(s, body, kind="text/html", *more):
        s.send_response(200); s.send_header("Content-Type", kind); s.send_header("Content-Length", str(len(body)))
        for name, value in more: s.send_header(name, value)
        s.end_headers(); s.wfile.write(body)

    def page(s, name):
        s.answer(("<!DOCTYPE html><meta charset=utf-8><title>page %s</title><h1>%s</h1>%s<script>setInterval(function () { fetch('/say?%s') }, 500)</script>" % (
            name, name, INSIDE.get(name, ""), name)).encode(), "text/html", ("Cache-Control", "max-age=600"))

    def do_GET(s):
        name, _, rest = s.path[1:].partition("?")
        if name == "say": seen[rest] = time.time(); return s.answer(b"")
        loads[name] = loads.get(name, 0) + 1; asked[name] = time.time()
        if name.startswith("slow"): time.sleep(3)
        if name == "stuck":
            s.send_response(200); s.send_header("Content-Type", "text/html"); s.send_header("Content-Length", "9000"); s.end_headers()
            s.wfile.write(b"<title>page stuck</title>it begins, and no more comes" + b" " * 2000); s.wfile.flush(); go_on.wait(120); return
        s.page(name); sent[name] = time.time()

    def log_message(s, *a): pass


def ok(good, what):
    global bad
    print(("ok: " if good else "BAD: ") + what, flush=True); bad += not good


def memory(left, total=499):
    with open(T + "/new", "w") as f: f.write("MemTotal:         %d kB\nMemFree:            9000 kB\nMemAvailable:     %d kB\n" % (total * 1000, left * 1000))
    os.rename(T + "/new", T + "/meminfo")


def quiet(share): global idle_share; idle_share = share     # how much of its time the processor of the pretended Mac has nothing to do


def stat():
    n = idle = 0
    while True:
        n += 100; idle += int(100 * idle_share)
        with open(T + "/stat.new", "w") as f: f.write("cpu  %d 0 0 %d 0 0 0 0 0 0\n" % (n - idle, idle))
        os.rename(T + "/stat.new", T + "/stat"); time.sleep(.3)


def alive(page): return time.time() - seen.get(page, 0) < 2.5


def until(what, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if what(): return True
        time.sleep(.3)
    return False


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()


def key(*names):
    x("windowfocus", window)
    for n in names: x("key", n); time.sleep(.5)


def title(): return x("getwindowname", window)


def picture(name):
    if os.environ.get("TABS_PICTURES"): subprocess.run("import -window root '%s/%s.png'" % (os.environ["TABS_PICTURES"], name), shell=True)


def processes(): return len(subprocess.run(["pgrep", "-P", str(browser.pid), "-f", "WebKitWebProcess"], capture_output=True, text=True).stdout.split())


def start(*pages, wait=None):
    global browser, window
    for d in (seen, loads, asked, sent): d.clear()
    go_on.clear(); home = tempfile.mkdtemp(dir=T)
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}
    env.update(HOME=home, WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", G_MESSAGES_DEBUG="all")
    browser = subprocess.Popen([T + "/g4-browser", *["%s/%s" % (site, p) for p in pages]], env=env, stdout=open(T + "/log", "a"), stderr=subprocess.STDOUT)
    if not until(lambda: all(alive(p) for p in (pages if wait is None else wait)), 60): ok(False, "the pages start: " + str(sorted(seen))); sys.exit(1)
    window = x("search", "--onlyvisible", "--name", "page").split("\n")[-1]


def end(): browser.terminate(); browser.wait(20)


def on(): key("ctrl+Tab"); time.sleep(.6)


def order():
    memory(300); start("slow-a", "slow-b", "slow-c", "slow-d"); at_once = min(os.cpu_count(), 2)
    ok(sent["slow-a"] <= asked["slow-c"], "the page in front comes before the third"); n = sorted(asked, key=asked.get)
    ok(n == ["slow-a", "slow-b", "slow-c", "slow-d"], "in their order: " + " ".join(n))
    most = max(sum(asked[b] <= asked[a] < sent[b] for b in asked) for a in asked); ok(most <= at_once, "%d at a time at most, on %d processors" % (most, os.cpu_count()))


def stuck():     # both places taken by pages that never finish
    memory(300); t = time.time(); start("one", "stuck", "stuck?2", "last", wait=["one", "last"]); ok(True, "two pages that never finish don't hold up the last: it was there after %d s" % (asked["last"] - t))


def busy():     # pages that load and compute, as they do on a Mac for a minute and more
    memory(300); quiet(.05); start("one", "stuck", "two", "last", wait=["one"]); time.sleep(8); ok(list(loads) == ["one"], "while the processor has nothing to spare, the others wait: " + " ".join(loads))
    ok(until(lambda: "stuck" in loads, 14), "but not for ever, when none loads (a page in front that moves all the time): page two begins"); time.sleep(22); ok("two" not in loads, "with one that loads and gets no further, the next waits: " + " ".join(loads))
    quiet(.95); t = time.time(); ok(until(lambda: alive("last"), 25) and "two" in loads, "the processor has time again: the others load, the last after %d s" % (asked["last"] - t)); end()
    quiet(.05); start("one", "stuck", "stuck?2", "two", "last", wait=["one"]); until(lambda: loads.get("stuck"), 25); t = asked["stuck"]; ok(until(lambda: loads.get("stuck") == 2, 75) and time.time() - t > 55, "never a moment to spare: the next begins %d s after one that still loads" % (time.time() - t))
    t = time.time(); ok(not until(lambda: "two" in loads, 75), "with two that load, the one after them waits longer"); ok(until(lambda: "two" in loads, 60), "but it begins too, after %d s" % (time.time() - t)); quiet(.95)


def link():     # a link opened in the background, by the middle button, while the page in front moves all the time
    memory(300); quiet(.05); start("link"); time.sleep(17); x("mousemove", "--window", window, 400, 420, "click", 2); t = time.time()
    ok(until(lambda: alive("behind"), 6) and title() == "page link", "a link opened behind a page that moves all the time loads at once: after %.1f s" % (time.time() - t)); quiet(.95)


def wait():
    memory(60); start("one", "two", "three", wait=["one"]); time.sleep(8); picture("waiting")
    ok("two" not in loads and "three" not in loads, "short of memory: the others wait"); ok(processes() == 1, "and have no process: %d" % processes())
    on(); ok(until(lambda: alive("two"), 20) and "three" not in loads, "clicked, page two loads"); memory(300); ok(until(lambda: alive("three"), 20), "with memory again, page three loads by itself")


idle_share = .95
parts = [order, stuck, busy, link, wait]
try:
    flags = subprocess.run("pkg-config --cflags --libs webkit2gtk-4.1 libxml-2.0 gtk+-3.0", shell=True, capture_output=True, text=True).stdout.split()
    subprocess.run(["cc", "-O1", "-g", "-std=gnu11", "-Wall", "-Wextra", "-Wno-unused-parameter", '-DTABS_MEMINFO="%s/meminfo"' % T, '-DTABS_STAT="%s/stat"' % T, "-o", T + "/g4-browser",
                    src + "/g4-browser.c", src + "/reader.c", *flags, "-lm"], check=True)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start(); threading.Thread(target=stat, daemon=True).start(); site = "http://127.0.0.1:%d" % server.server_port
    for part in [p for p in parts if not sys.argv[1:] or p.__name__ in sys.argv[1:]]:
        print("-- " + part.__name__, flush=True); part()
        if browser.poll() is None: end()
finally:
    if "browser" in globals() and browser.poll() is None: browser.kill()
    if bad: print(open(T + "/log").read()[-1500:])
    go_on.set(); shutil.rmtree(T, ignore_errors=True)
print("%d faults" % bad); sys.exit(bad > 0)
