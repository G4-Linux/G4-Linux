#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A page that was loading when the Mac went to sleep (browser/tabsleep.h, "After the Mac's own sleep"): its server never says another word, and
when the Mac is awake and has a network it's loaded again, once; what's there already, still coming, written into or sent by a form is left
alone. The real Browser on a virtual screen, and a server of this test's. The sleep is a clock set forward, and the network a switch. About a minute.

  browser-after-sleep.py            the checks; on Linux with WebKitGTK, Xvfb, and a compiler
  browser-after-sleep.py without    the Browser never notices a sleep: has to fail
"""
import collections, http.server, json, os, shlex, shutil, signal, subprocess, sys, tempfile, threading, time
sys.dont_write_bytecode = True
if "AFTER_SLEEP" not in os.environ:
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, AFTER_SLEEP="1")).returncode)
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); T = tempfile.mkdtemp(prefix=".after-sleep-", dir=os.path.expanduser("~")); H = T + "/home"; ANSWER = T + "/answer"
bad = looked = 0; browser = None; LOST = 4; LOOKS = 2; WITHOUT = sys.argv[1:] == ["without"]

SPY = r"""#define _GNU_SOURCE
#include <time.h>
#include <glib.h>
static int spy_slept, spy_off;
static int spy_clock(clockid_t c, struct timespec *t) { int r = clock_gettime(c, t); if (c == CLOCK_BOOTTIME) t->tv_sec += spy_slept; return r; }
#define clock_gettime spy_clock
#define TABS_ONLINE (!spy_off)
#define main browser_main
#include "g4-browser.c"
#undef main
static WebKitWebView *at(const char *site) { for (GList *l = views; l; l = l->next) if (!g_strcmp0(g_object_get_data(l->data, "site"), site)) return l->data; return NULL; }
static gboolean told(gpointer u)      /* a line for each thing to do */
{
	g_autofree char *all = NULL; g_file_get_contents(ANSWER ".do", &all, NULL, NULL); g_auto(GStrv) lines = g_strsplit(g_strstrip(all), "\n", -1);
	for (char **l = lines; *l; l++) {
		g_auto(GStrv) w = g_strsplit(*l, " ", 3); Browser *b = g_object_get_data(views->data, "browser");
		if (!strcmp(w[0], "sleep")) spy_slept += atoi(w[1]);
		else if (!strcmp(w[0], "off")) spy_off = atoi(w[1]);
		else if (!strcmp(w[0], "tab")) webkit_settings_set_enable_page_cache(settings, FALSE), g_object_set_data_full(G_OBJECT(new_tab(b, w[2], NULL, TRUE)), "site", g_strdup(w[1]), g_free);
		else if (!strcmp(w[0], "back")) webkit_web_view_go_back(at(w[1]));
		else if (!strcmp(w[0], "wrote")) written_in(at(w[1]), TRUE);
		else if (!strcmp(w[0], "run")) webkit_web_view_evaluate_javascript(at(w[1]), w[2], -1, NULL, NULL, NULL, NULL, NULL);
	}
	g_unlink(ANSWER ".do"); return TRUE;
}
static gboolean asked(gpointer u)
{
	FILE *f = fopen(ANSWER ".new", "w"); fprintf(f, "{\"timer\": %d", tabs_lost_soon != 0);
	for (GList *l = views; l; l = l->next) if (g_object_get_data(l->data, "site")) fprintf(f, ",\n\"%s\": {\"title\": \"%s\", \"uri\": \"%s\", \"loading\": %d, \"back\": %d, \"forward\": %d}", (char *)g_object_get_data(l->data, "site"), webkit_web_view_get_title(l->data) ?: "", webkit_web_view_get_uri(l->data) ?: "", webkit_web_view_is_loading(l->data), webkit_web_view_can_go_back(l->data), webkit_web_view_can_go_forward(l->data));
	fprintf(f, "}\n"); fclose(f); g_rename(ANSWER ".new", ANSWER); return TRUE;
}
int main(int argc, char **argv) { g_unix_signal_add(SIGUSR2, asked, NULL); g_unix_signal_add(SIGHUP, told, NULL); return browser_main(argc, argv); }
"""
# Each case has an address of its own (127.0.0.x), so that none waits for another's connections.
SITES = ["start", "silent", "half", "script", "picture", "form", "answer", "typed", "back", "link", "ever", "goes", "answers", "late", "off", "again"]
asked, served, awake = collections.Counter(), collections.defaultdict(list), threading.Event()
HEAD = "<!DOCTYPE html><meta charset=utf-8><title>%s</title>"


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1; return good


def until(what, seconds=20):
    end = time.time() + seconds
    while time.time() < end:
        if what(): return True
        time.sleep(.15)
    return False


class Site(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def silent(s): awake_for_good.wait(); s.close_connection = True

    def some(s, text, length=9000):      # the first part of a page, whose rest never comes
        s.send_response(200); s.send_header("Content-Type", "text/html"); s.send_header("Cache-Control", "no-store"); s.send_header("Content-Length", str(length)); s.end_headers(); s.wfile.write(text.encode() + b" " * 2000); s.wfile.flush()

    def whole(s, text, kind="text/html"):
        body = text.encode(); s.send_response(200); s.send_header("Content-Type", kind); s.send_header("Cache-Control", "no-store"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)

    def come(s):
        site = SITES[int(s.headers["Host"].split(":")[0].split(".")[-1]) - 1]; what = (site, s.command, s.path); asked[what] += 1; served[what].append(time.time()); return site, s.path, asked[what]

    def do_POST(s):
        site, path, n = s.come(); s.rfile.read(int(s.headers["Content-Length"]))
        if site == "answer": s.some(HEAD % "half an answer" + "<p>half")
        s.silent()

    def do_GET(s):
        site, path, n = s.come(); full = HEAD % "whole" + "<p>all of it"
        try:
            if path == "/favicon.ico" or site == "start": return s.whole(full)
            if site in ("form", "answer"): return s.whole(HEAD % "a form" + "<form id=f method=post action=/order><input name=a value=b></form>")
            if path == "/first": return s.whole(HEAD % "first" + "<p>first")
            if path == "/second": return s.whole(HEAD % "second" + "<p>second")
            if site == "again": return s.silent() if n == 2 else s.whole(HEAD % f"time {n}" + "<p>words")
            if site == "back": return s.silent() if n == 2 else s.whole(HEAD % f"time {n}" + "<p>words")
            if site == "script": return s.whole("document.title = 'whole'", "text/javascript") if path == "/x.js" and asked[site, "GET", "/x.js"] > 1 else s.silent() if path == "/x.js" else s.whole(HEAD % "waits" + "<script src=/x.js></script><p>words")
            if site == "picture": return s.silent() if path == "/x.png" else s.whole(HEAD % "there" + "<p>words<img src=/x.png>")
            if site == "goes":
                s.some(HEAD % "goes on" + "<p>half", 9000000)
                while not awake_for_good.wait(.4): s.wfile.write(b"<p>more words of a page that goes on and on " * 200); s.wfile.flush()
                return
            if site == "answers":
                awake.wait(); time.sleep(LOOKS + 1); return s.whole(full)
            if site == "ever" or n == 1: return s.some(HEAD % "half" + "<p>half") or s.silent() if site in ("half", "typed") else s.silent()
            s.whole(full)
        except (BrokenPipeError, ConnectionResetError): s.close_connection = True

    def log_message(s, *a): pass


awake_for_good = threading.Event()      # the end: whoever is still silent may go
def do(*what): until(lambda: not os.path.exists(ANSWER + ".do")); open(ANSWER + ".do", "w").write("\n".join(what)); os.kill(browser.pid, signal.SIGHUP); until(lambda: not os.path.exists(ANSWER + ".do"))
def url(site, path="/page"): return f"http://127.0.0.{SITES.index(site) + 1}:{PORT}{path}"
def tab(site, path="/page"): do(f"tab {site} {url(site, path)}"); time.sleep(.3)
def times(site, path="/page", how="GET"): return asked[site, how, path]


def now():
    if os.path.exists(ANSWER): os.unlink(ANSWER)
    os.kill(browser.pid, signal.SIGUSR2); until(lambda: os.path.exists(ANSWER)); return json.load(open(ANSWER))


def pages():     # the page processes of this test's Browser
    out = []
    for p in filter(str.isdigit, os.listdir("/proc")):
        try:
            if open(f"/proc/{p}/comm").read().strip() == "WebKitWebProces" and f"HOME={H}\0" in open(f"/proc/{p}/environ").read(): out.append(int(p))
        except OSError: pass
    return out


def checks():
    print("-- they wait, and the Mac is awake", flush=True)
    for s in ("silent", "half", "script", "picture", "typed", "ever", "goes", "answers"): tab(s)
    tab("form"); tab("answer"); tab("link", "/first"); tab("back"); tab("again"); until(lambda: now()["back"]["title"] == now()["again"]["title"] == "time 1" and now()["link"]["title"] == "first" and now()["answer"]["title"] == now()["form"]["title"] == "a form")
    do("run form f.submit()", "run answer f.submit()", f"run link location = '/page'", "run back location = '/second'", "run again location.reload()", "wrote typed"); until(lambda: now()["back"]["title"] == "second"); do("back back"); time.sleep(LOST + LOOKS * 3)
    n = now(); waiting = ["silent", "half", "script", "picture", "form", "answer", "typed", "back", "link", "ever", "goes", "answers", "again"]
    ok(all(n[s]["loading"] for s in waiting), "all of them still load: " + (", ".join(s for s in waiting if not n[s]["loading"]) or "yes"))
    before = {s: times(s, how="POST" if s in ("form", "answer") else "GET", path="/order" if s in ("form", "answer") else "/page") for s in waiting}; ok(before == {s: 1 + (s in ("back", "again")) for s in waiting} and not n["timer"], f"and none was asked for again: {before}")

    print("-- the Mac has slept for an hour", flush=True); t = time.time(); do("sleep 3600"); awake.set(); tab("late"); time.sleep(LOST + LOOKS * 2 + 3); n = now()
    for s, what in (("silent", "nothing of it had come"), ("half", "half of it had come"), ("link", "a link had been clicked")): ok(times(s) == 2 and n[s]["title"] == "whole" and not n[s]["loading"], f"{what}: asked for again after {served[s, 'GET', '/page'][-1] - t:.1f} s, and it's there")
    ok(n["link"]["back"], "and Back leads to the page with the link"); ok(times("script") == 2 and times("script", "/x.js") == 2 and n["script"]["title"] == "whole", "its script hadn't come: loaded again, and it's there")
    ok(times("back") == 3 and n["back"]["title"] == "time 3" and n["back"]["forward"] and not n["back"]["back"], "Back had been clicked: that page, and Forward still leads to the other one")
    ok(times("again") == 3 and n["again"]["title"] == "time 3" and not n["again"]["back"], "Reload had been pressed: once more, and no step more in the history")
    ok(times("picture") == 1 and n["picture"]["loading"] and n["picture"]["title"] == "there", "only a picture was missing: left alone"); ok(times("typed") == 1, "written into: left alone"); ok(times("goes") == 1 and n["goes"]["loading"], "it still comes: left alone")
    ok(times("answers") == 1 and n["answers"]["title"] == "whole", "its server answered after all: not asked again"); ok(times("late") == 1 and n["late"]["loading"], "began after the sleep: left alone")
    ok(times("form", "/order", "POST") == 1 and times("form", "/order") == 0, "a form was sent, without an answer: not sent again"); ok(times("answer", "/order", "POST") == 1 and times("answer", "/order") == 0, "a form was sent, with half an answer: not sent again")
    ok(times("ever") == 2 and not n["timer"], "silent for ever: asked for once more"); time.sleep(LOST + LOOKS * 2); ok(times("ever") == 2 and times("late") == 1, "and not a third time")

    print("-- it sleeps again, and has no network at first", flush=True); do("off 1"); tab("off"); do("sleep 600"); time.sleep(LOST * 2 + LOOKS + 1); n = now(); ok(times("off") == 1 and n["timer"], "no network: nothing is asked for"); t = time.time(); do("off 0"); ok(until(lambda: times("off") == 2, LOST * 2 + 3), "the network is back: asked for again") and ok(served["off", "GET", "/page"][-1] - t >= LOST - .5, f"{served['off', 'GET', '/page'][-1] - t:.1f} s after it")
    until(lambda: now()["off"]["title"] == "whole"); time.sleep(LOST + 1); n = now(); ok(times("ever") == 3 and times("form", "/order", "POST") == times("answer", "/order", "POST") == 1 and not n["timer"], "another sleep, another time for the silent one, the forms never, and no timer is left"); ok("CRITICAL" not in open(T + "/log", errors="replace").read(), "without a complaint")


try:
    os.makedirs(H + "/.cache"); os.makedirs(H + "/.config"); os.makedirs(T + "/part"); open(T + "/spy.c", "w").write(SPY)
    flags = lambda p: shlex.split(subprocess.run("pkg-config --cflags --libs " + p, shell=True, capture_output=True, text=True).stdout)
    subprocess.run(["cc", "-O1", "-w", "-shared", "-fPIC", "-o", T + "/part/g4-page.so", ROOT + "/browser/page-part.c", *flags("webkit2gtk-web-extension-4.1")], check=True)
    subprocess.run(["cc", "-O1", "-std=gnu11", "-w", f'-DANSWER="{ANSWER}"', f'-DFILTERS="{T}/none"', f'-DPAGE_PART="{T}/part"', f"-DTABS_LOST={LOST}", f"-DTABS_NOW_AND_THEN={LOOKS}", *(["-DTABS_SLEPT=1e9"] if WITHOUT else []), "-I", ROOT + "/browser", "-o", T + "/g4-browser", T + "/spy.c", ROOT + "/browser/reader.c", *flags("webkit2gtk-4.1 libxml-2.0 libsoup-3.0"), "-lm"], check=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}; env.update(HOME=H, WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", NO_AT_BRIDGE="1", GSETTINGS_BACKEND="memory", G_MESSAGES_DEBUG="all", LC_ALL="C.UTF-8")
    http.server.ThreadingHTTPServer.daemon_threads = True; PORT = 0
    for i in range(len(SITES)): server = http.server.ThreadingHTTPServer((f"127.0.0.{i + 1}", PORT), Site); PORT = server.server_port; threading.Thread(target=server.serve_forever, daemon=True).start()
    browser = subprocess.Popen([T + "/g4-browser", url("start")], env=env, stdout=open(T + "/log", "a"), stderr=subprocess.STDOUT); until(lambda: asked["start", "GET", "/page"], 60); time.sleep(2)
    checks()
finally:
    awake_for_good.set(); awake.set()
    if browser and browser.poll() is None: browser.kill()
    for p in pages():
        try: os.kill(p, signal.SIGKILL)
        except ProcessLookupError: pass      # (it has ended by itself meanwhile)
    if (bad or sys.exc_info()[0] not in (None, SystemExit)) and os.path.exists(T + "/log"): print(open(T + "/log", errors="replace").read()[-1500:])
    shutil.rmtree(T, ignore_errors=True)
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
