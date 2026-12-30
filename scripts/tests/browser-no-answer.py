#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A page that stands still (browser/noanswer.h): a script that never ends, and the bar that says so after 15 seconds, with "Wait" and "Stop It"; pages that are only slow, tabs out of sight, tabs that share a
process, and what's shown when a page was stopped or has crashed. The real Browser with our window manager and theme on a virtual screen, with real clicks; some three minutes.

  browser-no-answer.py                     the checks; on Linux with WebKitGTK, Xvfb, xdotool, a compiler, and the build root's fonts and icons if it's there
  browser-no-answer.py --pictures FOLDER   the bar and the two pages, light and dark
(Its folder is in the home folder: WebKit's sandbox, which it uses at the end, has no /var/tmp.)
"""
import http.server, json, os, re, shlex, shutil, signal, subprocess, sys, tempfile, threading, time
sys.dont_write_bytecode = True
PICTURES = os.path.abspath(sys.argv[2]) if sys.argv[1:2] == ["--pictures"] else ""
if "ANSWER_TEST" not in os.environ:
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, ANSWER_TEST="1")).returncode)
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); T = tempfile.mkdtemp(prefix=".no-answer-", dir=os.path.expanduser("~")); bad = looked = 0; browser = wm = None
H = T + "/home"; ANSWER = T + "/answer"; SHARE = os.path.expanduser("~/work/buildroot-ppc/usr/share"); AGAIN = 7

SPY = r"""#define main browser_main
#include "g4-browser.c"
#undef main
static gint64 last, most; static int fell;     /* the longest the window's own loop stood still, in us; and how often a page fell silent */
static gboolean beat(gpointer u) { gint64 n = g_get_monotonic_time(); if (last) most = MAX(most, n - last - 50000); last = n; return TRUE; }
static void tell(GtkWidget *w, gpointer f)
{
	GtkAllocation a; int x = 0, y = 0; const char *t = GTK_IS_BUTTON(w) ? gtk_button_get_label(GTK_BUTTON(w)) : GTK_IS_LABEL(w) ? gtk_label_get_text(GTK_LABEL(w)) : "";
	if (!gtk_widget_get_window(w) || !gtk_widget_get_mapped(w)) return;
	gtk_widget_get_allocation(w, &a); gdk_window_get_origin(gtk_widget_get_window(w), &x, &y); g_autofree char *q = g_strescape(t ? t : "", "\303\342\200\231\302\273");
	fprintf(f, ",\n{\"kind\": \"%s\", \"text\": \"%s\", \"x\": %d, \"y\": %d, \"w\": %d, \"h\": %d}", G_OBJECT_TYPE_NAME(w), q, x + (gtk_widget_get_has_window(w) ? 0 : a.x), y + (gtk_widget_get_has_window(w) ? 0 : a.y), a.width, a.height);
	if (GTK_IS_CONTAINER(w) && !WEBKIT_IS_WEB_VIEW(w)) gtk_container_forall(GTK_CONTAINER(w), tell, f);
}
static gboolean asked(gpointer u)
{
	Browser *b = views ? g_object_get_data(views->data, "browser") : NULL;
	FILE *f = fopen(ANSWER ".new", "w"); fprintf(f, "{\"most\": %d, \"timer\": %d, \"bar\": %d, \"tabs\": [", (int)(most / 1000), b && b->silent_soon, b && b->silent_bar); most = 0;
	for (GList *l = g_list_last(views); l; l = l->prev) fprintf(f, "%s{\"title\": \"%s\", \"uri\": \"%s\", \"silent\": %d, \"front\": %d}", l->next ? ", " : "", webkit_web_view_get_title(l->data) ?: "", webkit_web_view_get_uri(l->data) ?: "", rest_of(l->data)->silent > 0, in_front(l->data));
	fprintf(f, "], \"widgets\": [{\"kind\": \"\", \"text\": \"\"}");
	for (GList *l = gtk_window_list_toplevels(); l; l = l->next) if (GTK_IS_BIN(l->data) && gtk_widget_get_mapped(l->data) && gtk_bin_get_child(l->data)) tell(gtk_bin_get_child(l->data), f);
	fprintf(f, "]}\n"); fclose(f); g_rename(ANSWER ".new", ANSWER); return TRUE;
}
int main(int argc, char **argv) { g_unix_signal_add(SIGUSR2, asked, NULL); g_timeout_add(50, beat, NULL); return browser_main(argc, argv); }
"""
BUTTON = '<!DOCTYPE html><title>%s</title><body style="margin: 0"><p>%s</p><button style="position: fixed; inset: 60px 0 0 0; width: 100%%; height: 100%%" onclick="%s">%s</button>'
BUSY = "document.title = 'busy'; let t = Date.now(); while (Date.now() - t < %d); document.title = 'done'"
PAGES = {"loop": BUTTON % ("loop", "words " * 200, "for (;;);", "for ever"), "eight": BUTTON % ("eight", "", BUSY % 8000, "8 s"), "twenty": BUTTON % ("twenty", "", BUSY % 21000, "21 s"), "fine": BUTTON % ("fine", "", "document.title = 'clicked'", "fine"),
         "alert": BUTTON % ("alert", "", "alert('words'); document.title = 'read'", "alert"), "opener": BUTTON % ("opener", "", "window.open('/loop')", "open"), "loads": "<!DOCTYPE html><title>loads</title><p>words<script>setTimeout(() => { for (;;); }, 300)</script>"}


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
    def do_GET(s): body = PAGES.get(s.path[1:], "").encode(); s.send_response(200); s.send_header("Content-Type", "text/html; charset=utf-8"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)
    def log_message(s, *a): pass


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()
def key(*k): x("key", "--delay", 60, *k); time.sleep(.35)


def now():
    if os.path.exists(ANSWER): os.unlink(ANSWER)
    os.kill(browser.pid, signal.SIGUSR2); until(lambda: os.path.exists(ANSWER)); return json.load(open(ANSWER))


def widgets(kind, text=None): return [w for w in now()["widgets"] if kind == w["kind"] and text in (None, w["text"])]
def says(): return next((w["text"] for w in widgets("GtkLabel") if w["text"].startswith("This page isn’t answering")), None)
def titles(): return [t["title"] for t in now()["tabs"]]
def click(w, dy=None): x("mousemove", w["x"] + w["w"] // 2, w["y"] + (w["h"] // 2 if dy is None else dy)); time.sleep(.2); x("click", 1); return time.time()
def click_page(): return click(widgets("WebKitWebView")[0], 300)
def press(text): click(widgets("GtkButton", text)[0]); time.sleep(.5)
def bar_after(since, most): until(lambda: now()["bar"], most - (time.time() - since)); return time.time() - since if now()["bar"] else None


def pages():     # the page processes of this test's Browser
    out = []
    for p in filter(str.isdigit, os.listdir("/proc")):
        try:
            if open(f"/proc/{p}/comm").read().strip() == "WebKitWebProces" and f"HOME={H}\0" in open(f"/proc/{p}/environ").read(): out.append(int(p))
        except OSError: pass
    return out


def start(*names, **more):
    global browser
    browser = subprocess.Popen([T + "/g4-browser", *(f"{SITE}/{n}" for n in names)], env=dict(env, **more), stdout=open(T + "/log", "a"), stderr=subprocess.STDOUT)
    until(lambda: x("search", "--onlyvisible", "--class", "g4-browser"), 60); until(lambda: all(titles()[:1]), 30); time.sleep(1)


def end(): browser.terminate(); browser.wait(20); until(lambda: not pages(), 5); [os.kill(p, signal.SIGKILL) for p in pages()]


def look(dark):
    os.makedirs(H + "/.config/gtk-3.0", exist_ok=True)
    open(H + "/.config/gtk-3.0/settings.ini", "w").write(f"[Settings]\ngtk-theme-name = G4\ngtk-application-prefer-dark-theme = {'true' if dark else 'false'}\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n")
    subprocess.run(["xprop", "-root", "-f", "_G4_APPEARANCE", "8u", "-set", "_G4_APPEARANCE", "dark" if dark else "light"])


def picture(name): x("mousemove", 5, 5); time.sleep(.6); f = f"{PICTURES}/{name}.png"; subprocess.run(["import", "-window", "root", f]); print(f, flush=True)


def pictures():
    for dark in (False, True):
        look(dark); d = "dark" if dark else "light"
        start("loop"); bar_after(click_page(), 25); picture(f"no-answer-{d}"); press("Stop It"); time.sleep(1.5); picture(f"stopped-{d}"); os.kill(pages()[0], signal.SIGABRT); time.sleep(2); end()
        start("fine"); os.kill(pages()[0], signal.SIGABRT); time.sleep(2.5); os.kill(pages()[0], signal.SIGABRT); time.sleep(2.5); picture(f"crashed-{d}"); end()


def checks():
    print("-- all is well", flush=True); start("fine"); click_page(); key("a", "Down"); time.sleep(5); n = now(); ok(not n["timer"] and not n["bar"] and titles() == ["clicked"], "a page that answers: no bar, and no timer runs"); end()
    print("-- a script that never ends", flush=True); start("loop"); p = pages(); t = click_page(); time.sleep(9 - (time.time() - t)); n = now(); ok(n["timer"] and not n["bar"] and n["tabs"][0]["silent"], "after 9 s: it's known, and nothing is said yet"); s = bar_after(t, 30); ok(s and 14 < s < 18, f"the bar comes after {s and round(s, 1)} s")
    now(); time.sleep(3); n = now(); ok(says() == "This page isn’t answering." and not n["timer"], f"it says: {says()}, and no timer runs"); ok(n["most"] < 300, f"the window goes on: its longest pause in 3 s was {n['most']} ms"); w = {k: widgets(k)[0] for k in ("GtkInfoBar", "WebKitWebView")}; ok(w["GtkInfoBar"]["y"] + w["GtkInfoBar"]["h"] <= w["WebKitWebView"]["y"], f"it's above the page, {w['GtkInfoBar']['h']} lines high")
    press("Wait"); t = time.time(); n = now(); ok(not n["bar"] and n["timer"], "Wait: it's gone"); s = bar_after(t, AGAIN + 4); ok(s and s > AGAIN - 2, f"and there again after {s and round(s, 1)} s (the test's own time)")
    press("Stop It"); ok(until(lambda: titles() == ["This page was stopped"], 5) and not set(p) & set(pages()), "Stop It: its process is gone, and the page says that it was stopped"); n = now(); ok(not n["bar"] and not n["timer"], "no bar, no timer"); key("Tab"); key("Tab"); click(widgets("WebKitWebView")[0], 5); [(key("Tab"), key("Return"), time.sleep(.5)) for _ in range(3) if titles() != ["loop"]]
    ok(until(lambda: titles() == ["loop"], 5), "Open Again opens it again"); end()
    start("loop"); click_page(); time.sleep(5); os.kill(pages()[0], signal.SIGKILL); ok(until(lambda: "stopped" in titles()[0] or titles()[0] == "loop", 6) and not now()["timer"], "it ends by itself meanwhile: no timer is left"); end()

    print("-- slow pages", flush=True); start("eight"); click_page(); seen = False; e = time.time() + 14
    while time.time() < e: seen |= bool(now()["bar"]); time.sleep(.3)
    ok(not seen and titles() == ["done"] and not now()["timer"], "busy for 8 s: nothing is said"); end()
    start("twenty"); t = click_page(); s = bar_after(t, 20); ok(s, f"busy for 21 s: the bar after {s and round(s, 1)} s"); ok(until(lambda: not now()["bar"], 12) and until(lambda: titles() == ["done"], 5) and not now()["timer"], f"and gone by itself after {time.time() - t:.1f} s, when the page answers"); end()
    start("loads"); time.sleep(1); t = click_page(); s = bar_after(t, 25); ok(s and s < 18, f"busy for ever since it loaded, then a click: the bar {s and round(s, 1)} s after it"); press("Stop It"); ok(until(lambda: titles() == ["This page was stopped"], 5), "and Stop It stops it"); end()

    start("alert"); click_page(); time.sleep(1.5); v = widgets("WebKitWebView")[0]; x("mousemove", v["x"] + 30, v["y"] + v["h"] - 30, "click", 1); time.sleep(18); n = now(); ok(not n["bar"] and not n["timer"], "a page that shows an alert(), and a click beside it: nothing is said"); key("Return"); ok(until(lambda: titles() == ["read"], 5), "it goes on when that's read"); end()

    print("-- tabs", flush=True); start("loop", "fine"); until(lambda: titles()[1:] == ["fine"], 70); t = click_page(); time.sleep(6); key("ctrl+Tab"); time.sleep(1.5); m = now(); time.sleep(12); n = now(); ok(not m["timer"] and m["tabs"][1]["front"] and not m["tabs"][1]["silent"], "the tab beside it answers when it comes to the front"); ok(not n["bar"] and not n["timer"] and n["tabs"][0]["silent"] and n["tabs"][1]["front"], "a tab out of sight stands still: nothing is said, and no timer runs"); key("ctrl+Tab"); time.sleep(.3); n = now()["bar"]; ok(not n and until(lambda: now()["bar"], 3), "in front again: it's asked, and after a second there's the bar")
    key("ctrl+Tab"); ok(until(lambda: not now()["bar"], 2), "the other tab: no bar"); click_page(); ok(until(lambda: "clicked" in titles(), 5), "and it answers"); key("ctrl+Tab"); until(lambda: now()["bar"], 3); key("ctrl+w"); ok(until(lambda: titles() == ["clicked"], 5) and not now()["bar"], "Ctrl+W closes the one that stands still, and the bar with it"); end()
    start("loop", "fine"); until(lambda: titles()[1:] == ["fine"], 70); click_page(); time.sleep(1); key("ctrl+Tab"); time.sleep(4); t = time.time(); key("ctrl+Tab"); s = bar_after(t, 25); ok(s and s < 18, f"left before anybody noticed: the bar {s and round(s, 1)} s after it's in front again"); end()
    start("opener"); click_page(); until(lambda: titles() == ["opener", "loop"], 10); time.sleep(1); one = len(pages()) == 1; t = click_page(); bar_after(t, 25); ok(one and says() == "This page isn’t answering, nor is the tab that belongs with it.", f"a page opened by another shares its process: {says()}"); press("Stop It"); ok(until(lambda: titles() == ["This page was stopped"] * 2, 6), f"both are stopped: {titles()}"); end()
    open(T + "/log", "w").close(); start("loop"); click_page(); time.sleep(6); key("ctrl+q"); ok(until(lambda: browser.poll() is not None, 10), "Ctrl+Q while it stands still, before the bar: the Browser ends"); start("loop"); t = click_page(); bar_after(t, 25); key("ctrl+q"); ok(until(lambda: browser.poll() is not None, 10) and "CRITICAL" not in open(T + "/log", errors="replace").read(), "and with the bar, without a complaint")
    if browser.poll() is None: end()

    print("-- a page that crashes", flush=True); start("fine"); os.kill(pages()[0], signal.SIGABRT); time.sleep(3); [os.kill(q, signal.SIGABRT) for q in pages()] if titles() == ["fine"] else None; ok(until(lambda: titles() == ["This page stopped working"], 6), "it says so"); src = open(ROOT + "/browser/g4-browser.c").read(); ok(src.count('"Open Again")') == 2, "and has the same words to open it again as one that was stopped"); end()
    if subprocess.run(["bwrap", "--unshare-user", "--ro-bind", "/", "/", "--dev", "/dev", "true"], capture_output=True).returncode == 0:
        env.pop("WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS"); start("loop"); p = pages(); t = click_page(); s = bar_after(t, 30); press("Stop It"); ok(s and until(lambda: titles() == ["This page was stopped"] and not set(p) & set(pages()), 6), f"in WebKit's sandbox, as on a Mac: the bar after {s and round(s, 1)} s, stopped, its process gone"); end()
    else: print("   (no sandbox here: not looked at in it)")


try:
    for d in (H + "/.cache", H + "/.config", T + "/share/themes"): os.makedirs(d)
    shutil.copytree(ROOT + "/branding/desktop/theme", T + "/share/themes/G4"); open(T + "/spy.c", "w").write(SPY); os.makedirs(T + "/part")
    flags = lambda p: shlex.split(subprocess.run("pkg-config --cflags --libs " + p, shell=True, capture_output=True, text=True).stdout)
    subprocess.run(["cc", "-O1", "-w", "-shared", "-fPIC", "-o", T + "/part/g4-page.so", ROOT + "/browser/page-part.c", *flags("webkit2gtk-web-extension-4.1")], check=True)
    subprocess.run(["cc", "-O1", "-std=gnu11", "-w", f'-DANSWER="{ANSWER}"', f'-DFILTERS="{T}/none"', f'-DPAGE_PART="{T}/part"', f"-DSILENT_AGAIN={AGAIN}", "-I", ROOT + "/browser", "-o", T + "/g4-browser", T + "/spy.c", ROOT + "/browser/reader.c", *flags("webkit2gtk-4.1 libxml-2.0"), "-lm"], check=True)
    shutil.copytree(ROOT + "/apps/wm", T + "/wm"); subprocess.run("make -s clean; make -s -j2 CFLAGS=-O1", shell=True, cwd=T + "/wm", check=True, capture_output=True)
    open(T + "/fonts.conf", "w").write(f'<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd"><fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>{SHARE}/fonts/inter</dir><cachedir>{T}/fccache</cachedir></fontconfig>')
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}; env.update(HOME=H, XDG_DATA_DIRS=f"{T}/share:{SHARE}:/usr/local/share:/usr/share", FONTCONFIG_FILE=T + "/fonts.conf", WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", NO_AT_BRIDGE="1", GSETTINGS_BACKEND="memory", LC_ALL="C.UTF-8")
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start(); SITE = f"http://127.0.0.1:{server.server_port}"
    look(False); wm = subprocess.Popen([T + "/wm/g4-wm"], env=env, stdout=open(T + "/wm.log", "w"), stderr=subprocess.STDOUT); time.sleep(2)
    if PICTURES: os.makedirs(PICTURES, exist_ok=True); pictures(); raise SystemExit
    checks()
finally:
    for p in (browser, wm):
        if p and p.poll() is None: p.kill()
    for p in pages(): os.kill(p, signal.SIGKILL)
    if (bad or sys.exc_info()[0] not in (None, SystemExit)) and os.path.exists(T + "/log"): print(open(T + "/log", errors="replace").read()[-1500:])
    shutil.rmtree(T, ignore_errors=True)
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
