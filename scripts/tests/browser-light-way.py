#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A site's own light way (browser/lightway.h): its light edition, offered once and used from then on, and "Always use Reader for this site", with what happens when the light edition is gone or Reader finds no article. The real
Browser with our window manager and theme on a virtual screen, with real clicks, on pages of this test's own; what its server was asked for is what counts. Some two minutes.

  browser-light-way.py                     the checks; on Linux with WebKitGTK, Xvfb, xdotool, a compiler, and the build root's fonts and icons if it's there
  browser-light-way.py --pictures FOLDER   the bar, the menu and Reader's line, light and dark
"""
import http.server, json, os, re, shlex, shutil, signal, subprocess, sys, tempfile, threading, time
sys.dont_write_bytecode = True
PICTURES = os.path.abspath(sys.argv[2]) if sys.argv[1:2] == ["--pictures"] else ""
if "LIGHT_WAY" not in os.environ:
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, LIGHT_WAY="1")).returncode)
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); T = tempfile.mkdtemp(prefix="light-way-", dir=os.environ.get("TMPDIR", "/var/tmp")); bad = looked = 0; browser = wm = None
H = T + "/home"; ANSWER = T + "/answer"; SHARE = os.path.expanduser("~/work/buildroot-ppc/usr/share"); SITES = H + "/.config/g4-browser/sites.ini"

SPY = r"""#define main browser_main
#define LIGHT_TEST {"127.0.0.1", "^(http://127\\.0\\.0\\.1:\\d+)/full/(\\w*)", "\\1/lite/\\2", "^(http://127\\.0\\.0\\.1:\\d+)/lite/(\\w*)", "\\1/full/\\2"},
#include "g4-browser.c"
#undef main
static void tell(GtkWidget *w, gpointer f)
{
	GtkAllocation a; int x = 0, y = 0; const char *t = GTK_IS_BUTTON(w) ? gtk_button_get_label(GTK_BUTTON(w)) : GTK_IS_LABEL(w) ? gtk_label_get_text(GTK_LABEL(w)) : "";
	if (!gtk_widget_get_window(w) || !gtk_widget_get_mapped(w)) return;
	gtk_widget_get_allocation(w, &a); gdk_window_get_origin(gtk_widget_get_window(w), &x, &y); char high[129] = ""; for (int i = 0; i < 128; i++) high[i] = (char)(i + 128); g_autofree char *q = g_strescape(t ? t : "", high);
	fprintf(f, ",\n{\"kind\": \"%s\", \"text\": \"%s\", \"x\": %d, \"y\": %d, \"w\": %d, \"h\": %d, \"on\": %d}", G_OBJECT_TYPE_NAME(w), q, x + (gtk_widget_get_has_window(w) ? 0 : a.x), y + (gtk_widget_get_has_window(w) ? 0 : a.y), a.width, a.height, GTK_IS_CHECK_MENU_ITEM(gtk_widget_get_parent(w)) && gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(gtk_widget_get_parent(w))));
	if (GTK_IS_CONTAINER(w) && !WEBKIT_IS_WEB_VIEW(w)) gtk_container_forall(GTK_CONTAINER(w), tell, f);
}
static gboolean asked(gpointer u)
{
	Browser *b = views ? g_object_get_data(views->data, "browser") : NULL;
	FILE *f = fopen(ANSWER ".new", "w"); fprintf(f, "{\"bar\": %d, \"tabs\": [", b && b->offer_bar);
	for (GList *l = g_list_last(views); l; l = l->prev) fprintf(f, "%s{\"title\": \"%s\", \"uri\": \"%s\", \"front\": %d}", l->next ? ", " : "", webkit_web_view_get_title(l->data) ?: "", webkit_web_view_get_uri(l->data) ?: "", in_front(l->data));
	fprintf(f, "], \"widgets\": [{\"kind\": \"\", \"text\": \"\"}");
	for (GList *l = gtk_window_list_toplevels(); l; l = l->next) if (GTK_IS_BIN(l->data) && gtk_widget_get_mapped(l->data) && gtk_bin_get_child(l->data)) tell(gtk_bin_get_child(l->data), f);
	fprintf(f, "]}\n"); fclose(f); g_rename(ANSWER ".new", ANSWER); return TRUE;
}
int main(int argc, char **argv) { g_unix_signal_add(SIGUSR2, asked, NULL); return browser_main(argc, argv); }
"""
PARA = "".join(f"<p>Paragraph {i} of the story: the kauri, Aotearoa's great forest giants, are dying of a disease in the soil, and the rangers who look after the ranges say that walkers' boots carry it from track to track, more than the wind or the rain or the pigs ever did.</p>" for i in range(1, 9))
STORY = "/2026/12/30/what-the-rangers-say-of-the-kauri"; HERE = "http://127.0.0.1:%d"; THERE = "http://localhost:%d"
def links(title, *to): return f"<!DOCTYPE html><meta charset=utf-8><title>{title}</title><style>a{{position: fixed; left: 0; right: 0; height: 58px; background: #ddd}}</style><p style='margin-top: 500px'>words" + "".join(f'<a style="top: {60 * i}px" {"target=_blank" if t[0] == "+" else ""} href="{t.lstrip("+")}">{t}</a>' for i, t in enumerate(to))
def story(title): return f'<!DOCTYPE html><html><head><meta charset=utf-8><title>{title} - Test News</title><meta property="og:type" content="article"><meta property="og:site_name" content="Test News"></head><body><main><article><h1>{title}</h1>{PARA}</article></main><script>fetch("/ran")</script></body></html>'
PAGES = {"/full/": lambda: links("full front", "/full/page", "/lite/", "/full/gone"), "/lite/": lambda: links("light front", "/lite/page", "/full/", "/lite/gone"), "/full/page": lambda: links("full page"), "/lite/page": lambda: links("light page", "/full/page"), "/full/gone": lambda: links("full, not in the light one"),
         "/elsewhere": lambda: links("elsewhere", HERE + "/full/", HERE + STORY, HERE + "/full/gone", "+" + HERE + "/full/page", "+" + HERE + STORY), "/front": lambda: links("news front", STORY, "/short", "/2026/12/30/looks-like-an-article-but-is-none", "/2026/12/30/a-story-that-is-not-there-now", "/2026/12/30/the-old-address-of-the-story"),
         STORY: lambda: story("The kauri"), "/short": lambda: story("A short address"), "/2026/12/30/looks-like-an-article-but-is-none": lambda: links("only links", "/front")}


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1; good or print("       ", [t for t in now()["tabs"]] if browser.poll() is None else "it has ended", asked, flush=True); return good


def until(what, seconds=20):
    end = time.time() + seconds
    while time.time() < end:
        if what(): return True
        time.sleep(.15)
    return False


class Site(http.server.BaseHTTPRequestHandler):
    def do_GET(s):
        there = s.headers["Host"].startswith("localhost"); asked.append(s.path)
        if s.path == "/2026/12/30/the-old-address-of-the-story": s.send_response(301); s.send_header("Location", STORY); s.send_header("Content-Length", "0"); s.end_headers(); return
        page = PAGES.get(s.path); body = (page() if page else "<title>not there</title>").replace(HERE, HERE % s.server.server_port).encode(); s.send_response(200 if page else 404); s.send_header("Content-Type", "text/html; charset=utf-8"); s.send_header("Cache-Control", "no-store"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)
    def log_message(s, *a): pass


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()
def key(*k): x("key", "--delay", 60, *k); time.sleep(.35)


def now():
    if os.path.exists(ANSWER): os.unlink(ANSWER)
    os.kill(browser.pid, signal.SIGUSR2); until(lambda: os.path.exists(ANSWER)); return json.load(open(ANSWER))


def widgets(kind, text=None): return [w for w in now()["widgets"] if kind == w["kind"] and text in (None, w["text"])]
def titles(): return [t["title"] for t in now()["tabs"]]
def front(): return next(t for t in now()["tabs"] if t["front"])
def click(w, dy=None, button=1): x("mousemove", w["x"] + w["w"] // 2, w["y"] + (w["h"] // 2 if dy is None else dy)); time.sleep(.2); x("click", button); time.sleep(.3)
def link(n, button=1): click([w for w in widgets("WebKitWebView")][0], 60 * n + 30, button)
def top_line(dx): w = widgets("WebKitWebView")[0]; x("mousemove", w["x"] + dx, w["y"] + 36); time.sleep(.2); x("click", 1); time.sleep(.3)      # Reader's: "Show this page" at 470, "Always show its pages" at 610
def press(text): click(widgets("GtkButton", text)[0]); time.sleep(.4)
def shows(title, seconds=12): return until(lambda: front()["title"] == title, seconds)
def says(): return next((w["text"] for w in widgets("GtkLabel") if "light edition" in w["text"]), None)
def choices(): return re.sub(r"\s+", " ", open(SITES).read()).strip() if os.path.exists(SITES) else ""
def went(): a = list(asked); asked.clear(); return [p for p in a if "favicon" not in p]


def menu(): click(widgets("GtkMenuButton")[0]); time.sleep(.6); return {w["text"]: w for w in widgets("GtkAccelLabel")}
def choose(text): m = menu(); click(m[text]) if text in m else key("Escape"); time.sleep(.5)
def address(uri): key("ctrl+l"); key("ctrl+a"); x("type", "--delay", 25, uri); key("Return")


def start(*uris, keep=False):
    global browser
    if not keep: shutil.rmtree(H + "/.config/g4-browser", ignore_errors=True); shutil.rmtree(H + "/.local", ignore_errors=True)
    asked.clear(); browser = subprocess.Popen([T + "/g4-browser", *uris], env=env, stdout=open(T + "/log", "a"), stderr=subprocess.STDOUT)
    until(lambda: x("search", "--onlyvisible", "--class", "g4-browser"), 60); until(lambda: all(titles()[:1]), 30); time.sleep(1)


def end(): browser.terminate(); browser.wait(20)
def chosen(text): os.makedirs(os.path.dirname(SITES), exist_ok=True); open(SITES, "w").write(text)


def look(dark):
    os.makedirs(H + "/.config/gtk-3.0", exist_ok=True)
    open(H + "/.config/gtk-3.0/settings.ini", "w").write(f"[Settings]\ngtk-theme-name = G4\ngtk-application-prefer-dark-theme = {'true' if dark else 'false'}\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n")
    subprocess.run(["xprop", "-root", "-f", "_G4_APPEARANCE", "8u", "-set", "_G4_APPEARANCE", "dark" if dark else "light"])


def picture(name): time.sleep(.6); f = f"{PICTURES}/{name}.png"; subprocess.run(["import", "-window", "root", f]); print(f, flush=True)


def pictures():
    for dark in (False, True):
        look(dark); d = "dark" if dark else "light"
        start(A + "/full/"); x("mousemove", 5, 5); picture(f"light-offer-{d}"); menu(); picture(f"light-menu-{d}"); key("Escape"); end()
        shutil.rmtree(H + "/.config/g4-browser", ignore_errors=True); chosen("[127.0.0.1]\nreader=true\n"); start(A + STORY, keep=True); x("mousemove", 5, 5); picture(f"always-reader-{d}"); end()


def checks():
    print("-- the light edition is offered", flush=True); start(B + "/elsewhere"); ok(not says() and not choices(), "a site without one: nothing is said"); link(0); ok(shows("full front") and until(says, 3), f"a site that has one: {says()}")
    w = {k: widgets(k)[0] for k in ("GtkInfoBar", "WebKitWebView")}; ok(w["GtkInfoBar"]["y"] + w["GtkInfoBar"]["h"] <= w["WebKitWebView"]["y"], f"above the page, {w['GtkInfoBar']['h']} lines high"); link(0); ok(shows("full page") and says(), "on another page of the site it's still there"); key("ctrl+bracketleft"); shows("full front"); went()
    press("Use It"); ok(shows("light front") and not says() and went() == ["/lite/"] and choices() == "[127.0.0.1] light-offered=true light=true", f"Use It: the light edition, and it's kept: {choices()}"); link(0); ok(shows("light page"), "a link in it"); link(0); ok(shows("full page") and went() == ["/lite/page", "/full/page"], "its link to the full page leads there: one click, this once")
    address(A + "/full/"); ok(shows("light front") and went() == ["/lite/"], "the full edition's address, typed: the light one, and the other isn't asked for"); address(B + "/elsewhere"); shows("elsewhere"); went(); link(0); ok(shows("light front") and went() == ["/lite/"], "so does a link from another site")
    address(B + "/elsewhere"); shows("elsewhere"); went(); link(2); ok(shows("full, not in the light one") and went() == ["/lite/gone", "/full/gone"], "a page that isn't in the light edition: the full page"); address(B + "/elsewhere"); shows("elsewhere"); went(); link(0, 2); ok(until(lambda: "light front" in titles(), 20) and went() == ["/lite/"], "a middle click: in a new tab behind"); link(3); ok(shows("light page") and went() == ["/lite/page"], "a link that opens a tab itself"); end()
    start(A + "/full/", keep=True); ok(titles() == ["light front"] and went() == ["/lite/"], "the next start, from the command line too"); m = menu(); it = "Use this site's light edition"; ok(m[it]["on"], "it's ticked in the menu"); click(m[it]); ok(shows("full front") and choices() == "[127.0.0.1] light-offered=true", "taken away there: the full edition at once"); address(A + "/full/"); time.sleep(1.5); ok(titles() == ["full front"] and not says(), "and from then on, without being offered again"); choose(it); ok(shows("light front"), "ticked again: the light one"); end()
    start(A + "/full/"); until(says, 3); press("No, Thanks"); ok(not says() and titles() == ["full front"], "No, Thanks: it's gone"); end(); start(A + "/full/", keep=True); time.sleep(1); ok(not says(), "and isn't offered again"); end()
    start(A + "/full/"); until(says, 3); address(B + "/elsewhere"); ok(shows("elsewhere") and not says(), "another site without an answer: the bar goes"); link(0); shows("full front"); time.sleep(1); ok(not says(), "it was offered once"); m = menu(); ok(it in m and not m[it]["on"], "the menu has it"); key("Escape"); address(B + "/elsewhere"); shows("elsewhere"); ok(it not in menu(), "but not for a site without one"); key("Escape"); end()

    print("-- always in Reader", flush=True); it = "Always use Reader for this site"; start(A + "/front"); ok(not menu()[it]["on"], "off, until it's chosen"); key("Escape"); choose(it); ok(choices() == "[127.0.0.1] reader=true" and titles() == ["news front"], "chosen on a page that's no article: it's kept, and the page stays"); went()
    link(0); ok(shows("The kauri") and went() == [STORY], "an article: straight in Reader; its page was asked for once, and none of its scripts ran"); top_line(470); ok(shows("The kauri - Test News") and front()["uri"] == A + STORY, "\"Show this page\": the page itself"); time.sleep(1); ok(titles() == ["The kauri - Test News"], "and it stays"); key("ctrl+r"); time.sleep(2); ok(titles() == ["The kauri - Test News"], "loaded again too"); key("ctrl+bracketleft"); ok(shows("The kauri"), "Back: Reader"); key("ctrl+bracketleft"); ok(shows("news front"), "Back: the front page"); went()
    link(1); ok(shows("A short address") and went().count("/short") == 1, "an address that doesn't look like an article's: Reader, once its HTML has come, without a second load"); key("ctrl+bracketleft"); ok(shows("A short address - Test News"), "Back: its page, which stays"); time.sleep(1); ok(titles() == ["A short address - Test News"], "it does"); key("ctrl+bracketleft"); shows("news front"); went()
    link(2); ok(shows("only links") and front()["uri"].endswith("but-is-none"), "one that only looks like it: the page"); link(0); shows("news front"); went(); link(2); ok(shows("only links") and len(went()) == 1, "the second time without trying Reader first"); link(0); shows("news front"); link(3); ok(shows("not there"), "one that isn't there: the site's own words"); address(A + "/front"); shows("news front"); went(); link(4); ok(shows("The kauri"), "one that has moved: Reader"); click(widgets("WebKitWebView")[0], 200); key("Tab", "Return"); ok(shows("The kauri - Test News"), "and from there to its page, by the link at its end")
    address(B + "/elsewhere"); shows("elsewhere"); went(); link(1); ok(shows("The kauri") and went() == [], "a link from another site, to one it has just had: it isn't even asked for again"); address(B + "/elsewhere"); shows("elsewhere"); link(1, 2); ok(until(lambda: titles().count("The kauri") == 1, 20), "a middle click"); link(4); ok(shows("The kauri"), "a link that opens a tab itself")
    top_line(610); ok(shows("The kauri - Test News") and "reader" not in choices(), "\"Always show its pages\": the page, and the choice is gone"); address(A + "/front"); shows("news front"); link(0); ok(shows("The kauri - Test News"), "the next article: its page"); choose(it); ok(shows("The kauri") and "reader=true" in choices(), "chosen on an article: Reader at once"); choose(it); ok(shows("The kauri - Test News") and "reader" not in choices(), "taken away in Reader: the page"); end()
    chosen("[127.0.0.1]\nreader=true\nlight=true\n"); start(A + STORY, keep=True); ok(shows("The kauri") and went() == [STORY], "both choices, from the command line: an article in Reader"); address(A + "/full/"); ok(shows("light front"), "the front page in the light edition"); end()
    ok("CRITICAL" not in open(T + "/log", errors="replace").read(), "no complaint from GTK or GLib")


asked = []
try:
    for d in (H + "/.cache", H + "/.config", T + "/share/themes"): os.makedirs(d)
    shutil.copytree(ROOT + "/branding/desktop/theme", T + "/share/themes/G4"); open(T + "/spy.c", "w").write(SPY); os.makedirs(T + "/part")
    flags = lambda p: shlex.split(subprocess.run("pkg-config --cflags --libs " + p, shell=True, capture_output=True, text=True).stdout)
    subprocess.run(["cc", "-O1", "-std=gnu11", "-w", f'-DANSWER="{ANSWER}"', f'-DFILTERS="{T}/none"', f'-DPAGE_PART="{T}/part"', "-I", ROOT + "/browser", "-o", T + "/g4-browser", T + "/spy.c", ROOT + "/browser/reader.c", *flags("webkit2gtk-4.1 libxml-2.0"), "-lm"], check=True)
    shutil.copytree(ROOT + "/apps/wm", T + "/wm"); subprocess.run("make -s clean; make -s -j2 CFLAGS=-O1", shell=True, cwd=T + "/wm", check=True, capture_output=True)
    open(T + "/fonts.conf", "w").write(f'<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd"><fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>{SHARE}/fonts/inter</dir><cachedir>{T}/fccache</cachedir></fontconfig>')
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}; env.update(HOME=H, XDG_DATA_DIRS=f"{T}/share:{SHARE}:/usr/local/share:/usr/share", FONTCONFIG_FILE=T + "/fonts.conf", WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", NO_AT_BRIDGE="1", GSETTINGS_BACKEND="memory", LC_ALL="C.UTF-8")
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start(); A = f"http://127.0.0.1:{server.server_port}"; B = f"http://localhost:{server.server_port}"
    look(False); wm = subprocess.Popen([T + "/wm/g4-wm"], env=env, stdout=open(T + "/wm.log", "w"), stderr=subprocess.STDOUT); time.sleep(2)
    if PICTURES: os.makedirs(PICTURES, exist_ok=True); pictures(); raise SystemExit
    checks()
finally:
    for p in (browser, wm):
        if p and p.poll() is None: p.kill()
    if (bad or sys.exc_info()[0] not in (None, SystemExit)) and os.path.exists(T + "/log"): print(open(T + "/log", errors="replace").read()[-1500:])
    shutil.rmtree(T, ignore_errors=True)
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
