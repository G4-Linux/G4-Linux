#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The Browser's last step against a page that brings the Mac to a standstill (browser/standstill.h), on a virtual screen:
which page is ended, and that none is while the window answers. What the kernel says of the memory is pretended, and so is
the window's silence; the pages, their processes and their memory are real.

  browser-standstill.py     on Linux with WebKitGTK, Xvfb, xdotool and a compiler; browser/ is taken from beside this folder
"""
import http.server, os, shutil, signal, subprocess, sys, tempfile, threading, time
if not os.environ.get("STANDSTILL_TEST"): os.environ["STANDSTILL_TEST"] = "1"; os.execvp("xvfb-run", ["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv])
src = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../browser")); T = tempfile.mkdtemp(prefix="standstill-"); bad = 0; seen = {}


class H(http.server.BaseHTTPRequestHandler):
    def do_GET(s):     # /NAME/MB: a page that holds so much, says every half second that it lives, and has a box to write in
        n = s.path[1:].split("/"); body = b""
        if n[0] == "say": seen[n[1]] = time.time()
        else: body = ("<!DOCTYPE html><title>page %s</title><h1>%s</h1><textarea autofocus rows=20 cols=80></textarea><script>var a = []; for (var i = 0; i < %s; i++) a.push(new Uint8Array(1 << 20).fill(i + 1));"
                      "setInterval(function () { fetch('/say/%s') }, 500)</script>" % (n[0], n[0], n[1], n[0])).encode()
        s.send_response(200); s.send_header("Content-Type", "text/html"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)

    def log_message(s, *a): pass


def ok(good, what):
    global bad
    print(("ok: " if good else "BAD: ") + what, flush=True); bad += not good


def until(what, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if what(): return True
        time.sleep(.3)
    return False


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()
def alive(page): return time.time() - seen.get(page, 0) < 2.5
def pressed(yes): open(T + "/pressed", "w").close() if yes else os.path.exists(T + "/pressed") and os.unlink(T + "/pressed")


def start(*pages):
    global browser, window
    seen.clear(); pressed(False); env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}
    env.update(HOME=tempfile.mkdtemp(dir=T), WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", STANDSTILL_LOG="1", G_MESSAGES_DEBUG="all")
    browser = subprocess.Popen([T + "/g4-browser", *["%s/%s" % (site, p) for p in pages]], env=env, stdout=open(T + "/log", "w"), stderr=subprocess.STDOUT)
    if not until(lambda: all(alive(p.split("/")[0]) for p in pages), 60 + 30 * len(pages)): ok(False, "the pages start: " + str(sorted(seen))); sys.exit(1)
    window = x("search", "--onlyvisible", "--name", "page").split("\n")[-1]; time.sleep(5)     # (until every page's process is known)


def write():
    x("windowfocus", window); x("mousemove", "--window", window, 300, 260, "click", 1); time.sleep(.6); x("type", "--delay", "60", "a letter"); time.sleep(.6)


def still(seconds): os.kill(browser.pid, signal.SIGUSR2); time.sleep(seconds)     # the window's own loop stands still for 14 s
def next_tab(): x("windowfocus", window); x("key", "ctrl+Tab"); time.sleep(1)
def end(): browser.terminate(); browser.wait(20)
def ended(): return [l for l in open(T + "/log", errors="replace") if l.startswith("standstill:")]


try:
    flags = subprocess.run("pkg-config --cflags --libs webkit2gtk-4.1 libxml-2.0", shell=True, capture_output=True, text=True).stdout.split()
    with open(T + "/test.c", "w") as f: f.write("""#define _GNU_SOURCE
#include <poll.h>
#include <unistd.h>
static int test_wait(struct pollfd *p, int ms) { for (int t = 0; ms < 0 || t < ms; t += 100) { static int n; usleep(100000); if (!access("%s/pressed", F_OK) && ++n %% 10 == 0) { p->revents = POLLPRI; return 1; } } p->revents = 0; return 0; }
#define STANDSTILL_WAIT(p, ms) test_wait(p, ms)
#define STANDSTILL_MEMINFO "%s/meminfo"
#include "%s/g4-browser.c"
static gboolean silence(gpointer u) { (void)u; g_usleep(14000000); return TRUE; }
__attribute__((constructor)) static void on_signal(void) { g_unix_signal_add(SIGUSR2, silence, NULL); }
""" % (T, T, src))
    subprocess.run(["cc", "-O1", "-g", "-std=gnu11", "-Wall", "-Wextra", "-Wno-unused-parameter", "-I", src, "-o", T + "/g4-browser", T + "/test.c", src + "/reader.c", *flags, "-lm"], check=True)
    def memory(swap):     # (so a page of 250 MB is one that counts, and one of 120 MB a fair part)
        with open(T + "/meminfo.new", "w") as f: f.write("MemTotal: 1000000 kB\nMemAvailable: 50000 kB\nSwapTotal: 2500000 kB\nSwapFree: %d kB\n" % swap)
        os.rename(T + "/meminfo.new", T + "/meminfo")
    memory(20000)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start(); site = "http://127.0.0.1:%d" % server.server_port

    print("-- the largest", flush=True); start("small/20", "big/330", "middle/160"); pressed(True); time.sleep(22); ok(not ended() and all(alive(p) for p in ("small", "big", "middle")), "memory short for 22 s, but the window answers: none is ended")
    still(16); ok(until(ended, 5) and not alive("big") and alive("small") and alive("middle"), "the window silent: the largest is ended, the others live"); print("    " + "".join(ended()).strip()); end()

    print("-- room in the swap", flush=True); memory(2000000); start("small/20", "big/330"); pressed(True); time.sleep(4); still(18); ok(not ended() and alive("big") and alive("small"), "the window silent, but there's room in the swap file: none is ended")
    memory(20000); still(16); ok(until(ended, 5) and not alive("big") and alive("small"), "the swap file full as well: the largest is ended"); end()

    print("-- none that counts", flush=True); start("small/20", "middle/160"); pressed(True); time.sleep(4); still(18); ok(not ended() and alive("small") and alive("middle"), "none holds a quarter of the memory: none is ended"); end()

    print("-- somebody writes in the largest", flush=True); start("big/330", "small/20", "middle/160"); write(); pressed(True); time.sleep(4); still(16)
    ok(until(ended, 5) and alive("big") and alive("small") and not alive("middle"), "another that holds a fair part goes before it"); print("    " + "".join(ended()).strip())
    time.sleep(22); n = len(ended()); still(16); ok(until(lambda: len(ended()) > n, 5) and not alive("big") and alive("small"), "still at a standstill, and no such other left: then that one"); end()

    print("-- written in a tab that's behind by now", flush=True); start("big/330", "middle/160"); write(); next_tab(); pressed(True); time.sleep(4); still(16); ok(until(ended, 5) and alive("big") and not alive("middle"), "it stays as well"); end()

    print("-- somebody writes in another", flush=True); start("small/20", "big/330", "middle/160"); write(); pressed(True); time.sleep(4); still(16); ok(until(ended, 5) and not alive("big") and alive("small") and alive("middle"), "the largest goes"); end()

    print("-- eight tabs, the fifth written in", flush=True); start("a/20", "b/20", "c/160", "d/20", "e/330", "f/20", "g/20", "h/20"); [next_tab() for _ in range(4)]; write(); pressed(True); time.sleep(4); still(16)
    ok(until(ended, 5) and alive("e") and not alive("c"), "the right one is known among eight"); end()
finally:
    if "browser" in globals() and browser.poll() is None: browser.kill()
    if bad and os.path.exists(T + "/log"): print("".join(l for l in open(T + "/log", errors="replace") if "process " in l or "standstill" in l or "CRITICAL" in l)[-2500:])
    shutil.rmtree(T, ignore_errors=True)
print("%d faults" % bad); sys.exit(bad > 0)
