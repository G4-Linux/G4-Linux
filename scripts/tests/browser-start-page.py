#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What the Browser opens with (browser/startpage.h): its start page or a page of the person's own, chosen in the settings window or written into settings.ini, good addresses and broken ones.
The real Browser with our window manager and theme on a virtual screen; a few lines around it say what its windows and tabs show.

  browser-start-page.py                     the checks, some two minutes; on Linux with WebKitGTK, Xvfb, xdotool, a compiler, and the build root's fonts and icons if it's there
  browser-start-page.py --pictures FOLDER   pictures of what it's about, light and dark
"""
import http.server, json, os, re, shlex, shutil, signal, subprocess, sys, tempfile, threading, time
sys.dont_write_bytecode = True
PICTURES = os.path.abspath(sys.argv[2]) if sys.argv[1:2] == ["--pictures"] else ""
if "START_TEST" not in os.environ:
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, START_TEST="1")).returncode)
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); T = tempfile.mkdtemp(prefix="start-page-", dir=os.environ.get("TMPDIR", "/var/tmp")); bad = looked = 0; browser = wm = None
H = T + "/home"; CONF = H + "/.config/g4-browser"; INI = CONF + "/settings.ini"; DATA = H + "/.local/share/g4-browser"; ANSWER = T + "/answer"; SHARE = os.path.expanduser("~/work/buildroot-ppc/usr/share")

SPY = r"""#define main browser_main
#include "g4-browser.c"
#undef main
static const char *said(const char *s) { static char *q[4]; static int n; n = (n + 1) % 4; g_free(q[n]); g_autofree char *v = g_utf8_make_valid(s ? s : "", -1); GString *o = g_string_new(NULL);
	for (char *c = v; *c; c++) { if (*c == '"' || *c == '\\') g_string_append_c(o, '\\'); if ((guchar)*c < 32) g_string_append_printf(o, "\\u%04x", *c); else g_string_append_c(o, *c); } return q[n] = g_string_free(o, FALSE); }
static void tell(GtkWidget *w, gpointer f)
{
	GtkAllocation a; int x = 0, y = 0;
	const char *t = GTK_IS_MENU_ITEM(w) ? gtk_menu_item_get_label(GTK_MENU_ITEM(w)) : GTK_IS_BUTTON(w) ? gtk_button_get_label(GTK_BUTTON(w)) : GTK_IS_LABEL(w) ? gtk_label_get_text(GTK_LABEL(w)) : GTK_IS_ENTRY(w) ? gtk_entry_get_text(GTK_ENTRY(w)) : "";
	if (!gtk_widget_get_window(w) || !gtk_widget_get_mapped(w)) return;
	gtk_widget_get_allocation(w, &a); gdk_window_get_origin(gtk_widget_get_window(w), &x, &y);
	fprintf(f, ",\n{\"kind\": \"%s\", \"text\": \"%s\", \"x\": %d, \"y\": %d, \"w\": %d, \"h\": %d, \"can\": %d, \"focus\": %d, \"on\": %d}", G_OBJECT_TYPE_NAME(w), said(t), x + (gtk_widget_get_has_window(w) ? 0 : a.x), y + (gtk_widget_get_has_window(w) ? 0 : a.y), a.width, a.height,
	        gtk_widget_is_sensitive(w), gtk_widget_has_focus(w), GTK_IS_TOGGLE_BUTTON(w) ? gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)) : GTK_IS_CHECK_MENU_ITEM(w) ? gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(w)) : 0);
	if (GTK_IS_CONTAINER(w) && !WEBKIT_IS_WEB_VIEW(w)) gtk_container_forall(GTK_CONTAINER(w), tell, f);
}
static gboolean asked(gpointer u)
{
	FILE *f = fopen(ANSWER ".new", "w"); fprintf(f, "{\"tabs\": [");
	for (GList *l = g_list_last(views); l; l = l->prev) fprintf(f, "%s{\"uri\": \"%s\", \"title\": \"%s\", \"tab\": \"%s\", \"front\": %d}", l->next ? ", " : "", said(webkit_web_view_get_uri(l->data)), said(webkit_web_view_get_title(l->data)),
		said(gtk_label_get_text(g_object_get_data(l->data, "label"))), in_front(l->data));
	fprintf(f, "], \"widgets\": [{\"kind\": \"\", \"text\": \"\"}");
	for (GList *l = gtk_window_list_toplevels(); l; l = l->next) if (GTK_IS_BIN(l->data) && gtk_widget_get_mapped(l->data) && gtk_bin_get_child(l->data)) tell(gtk_bin_get_child(l->data), f);
	fprintf(f, "]}\n"); fclose(f); g_rename(ANSWER ".new", ANSWER); return TRUE;
}
int main(int argc, char **argv) { g_unix_signal_add(SIGUSR2, asked, NULL); return browser_main(argc, argv); }
"""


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
    asked = []; pages = {}

    def do_GET(s):
        Site.asked.append(s.path); name = s.path.strip("/").split("?")[0]; body = Site.pages.get(name, f"<!DOCTYPE html><title>{name or 'home'}</title><p>{name}").encode()
        s.send_response(200); s.send_header("Content-Type", "text/html; charset=utf-8"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)

    def log_message(s, *a): pass


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()
def key(*k): x("key", "--delay", 60, *k); time.sleep(.35)


def now():
    if os.path.exists(ANSWER): os.unlink(ANSWER)
    os.kill(browser.pid, signal.SIGUSR2); until(lambda: os.path.exists(ANSWER)); return json.load(open(ANSWER))


def tabs(): return now()["tabs"]
def widgets(kind=None, text=None): return [w for w in now()["widgets"] if kind in (None, w["kind"]) and text in (None, w["text"])]
def click(w, button=1, dx=None): x("mousemove", w["x"] + (w["w"] // 2 if dx is None else dx), w["y"] + w["h"] // 2); time.sleep(.2); x("click", button); time.sleep(.5)
def front(name): x("windowactivate", "--sync", x("search", "--onlyvisible", "--name", name).split("\n")[-1]); time.sleep(.4)
def address(): return widgets("GtkEntry")[0]
def setting(k): m = re.search(rf"^{k}=(.*)$", open(INI).read() if os.path.exists(INI) else "", re.M); return m[1] if m else None
def main_menu(): click(max(widgets("GtkMenuButton"), key=lambda w: w["x"])); time.sleep(.4)


def start(*args, ini=None, marks=None, keep=False):
    global browser
    if not keep:
        for d in (CONF, DATA): shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
        if ini: open(INI, "w").write(ini)
        if marks: open(DATA + "/bookmarks.tsv", "w").write("".join(f"{u}\t{t}\n" for u, t in marks))
    browser = subprocess.Popen([T + "/g4-browser", *args], env=env, stdout=open(T + "/log", "a"), stderr=subprocess.STDOUT)
    until(lambda: x("search", "--onlyvisible", "--class", "g4-browser"), 60); time.sleep(.5); settled()


def settled(): until(lambda: all(t["uri"] and (t["title"] or t["uri"].endswith("blank")) for t in tabs()), 30); time.sleep(.6)
def end(): browser.terminate(); browser.wait(20); time.sleep(.3)


def look(dark):
    os.makedirs(H + "/.config/gtk-3.0", exist_ok=True)
    open(H + "/.config/gtk-3.0/settings.ini", "w").write(f"[Settings]\ngtk-theme-name = G4\ngtk-application-prefer-dark-theme = {'true' if dark else 'false'}\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n")
    subprocess.run(["xprop", "-root", "-f", "_G4_APPEARANCE", "8u", "-set", "_G4_APPEARANCE", "dark" if dark else "light"])


def picture(name): x("mousemove", 5, 5); time.sleep(.6); f = f"{PICTURES}/{name}.png"; subprocess.run(["import", "-window", "root", f]); print(f, flush=True)


def opens_with():
    print("-- what it opens with", flush=True); own = SITE + "/mine"; page = T + "/page.html"; open(page, "w").write("<!DOCTYPE html><title>A file</title>")
    start(); ok([t["tab"] for t in tabs()] == ["Start Page"] and address()["text"] == "" and address()["focus"], "nothing chosen: the start page, with the keyboard in the address box"); end()
    start(ini="[engine]\ncompiler=off\n[tabs]\nsleep=false\n"); ok(tabs()[0]["title"] == "Start Page" and setting("sleep") == "false", "settings from before: the start page, and they are as they were"); end()
    for what, typed, wants in (("an address", own, own), ("a file", page, "file://" + page), ("a file that's gone", "/nowhere.html", ""), ("nothing", "", ""), ("words", "my page", ""), ("a word", "kauri", ""), ("half an address", "https://", ""), ("another kind", "javascript:alert(1)", ""), ("dots", "...", "")):
        start(ini=f"[start]\nopens-with=home\nhome={typed}\n"); t = tabs(); ok(len(t) == 1 and (t[0]["uri"] == wants if wants else t[0]["title"] == "Start Page"), f"{what}, \"{typed}\": {t[0]['title']}")
        if typed == own:
            ok(not address()["focus"] and address()["text"] == own, "its page has the keyboard, its address is in the box"); key("ctrl+t"); time.sleep(1.5); settled(); ok(tabs()[-1]["title"] == "Start Page", "a new tab: the start page")
            subprocess.run([T + "/g4-browser"], env=env, timeout=30, capture_output=True); time.sleep(2); settled(); ok([t["title"] for t in tabs()] == ["mine", "Start Page", "Start Page"], "opened once more while it runs: a window with the start page")
        end()
    start(SITE + "/given", ini=f"[start]\nopens-with=home\nhome={own}\n"); ok([t["title"] for t in tabs()] == ["given"], "an address on the command line: that alone"); end()
    start(ini=f"[start]\nopens-with=start\nhome={own}\n"); ok(tabs()[0]["title"] == "Start Page", "the start page chosen, an address kept: the start page"); end()

    print("-- in the settings window", flush=True); start(SITE + "/front", ini="[engine]\n# mine\njit=true\n"); key("ctrl+comma"); until(lambda: widgets("GtkRadioButton", "Its start page")); time.sleep(.8)
    r = lambda t: widgets("GtkRadioButton", t)[0]; note = lambda: [w["text"] for w in widgets("GtkLabel") if "start page is opened" in w["text"]]
    ok(r("Its start page")["on"] and not note() and setting("opens-with") is None, "the start page is chosen, and nothing written")
    click(r("A page of your own"), dx=20); ok(setting("opens-with") == "home" and len(note()) == 1, f"a page of your own, no address yet: {note()}")
    e = min((w for w in widgets("GtkEntry") if w["y"] > r("A page of your own")["y"]), key=lambda w: abs(w["x"] - r("A page of your own")["x"])); click(e); x("type", "--delay", 40, "no page"); time.sleep(1); ok(setting("home") == "no page" and len(note()) == 1, f"\"no page\": {note()}")
    key("ctrl+a"); x("type", "--delay", 40, "example.co.nz"); key("Escape"); time.sleep(.5); ok(setting("home") == "example.co.nz" and not widgets("GtkRadioButton"), "an address, and the window closed at once: it's written")
    key("ctrl+comma"); until(lambda: widgets("GtkRadioButton")); time.sleep(.8); ok(r("A page of your own")["on"] and any(w["text"] == "example.co.nz" for w in widgets("GtkEntry")) and not note(), "opened again it shows that")
    click(r("Its start page"), dx=20); ok(setting("opens-with") == "start", "the start page again"); click(widgets("GtkButton", "Use This Page")[0]); time.sleep(.8); ok(setting("home") == SITE + "/front" and setting("opens-with") == "home" and "# mine" in open(INI).read() and setting("jit") == "true", f"Use This Page: {setting('home')}, and the rest of the file is still there"); end()
    start(keep=True); ok(tabs()[0]["title"] == "front", "the next start opens it"); end()


PARTS = [opens_with]


def pictures():
    for dark in (False, True):
        look(dark); d = "dark" if dark else "light"
        start(SITE + "/front", ini=f"[start]\nopens-with=home\nhome={SITE.replace('127.0.0.1', 'localhost')}/\n"); key("ctrl+comma"); time.sleep(2); picture(f"settings-{d}"); end()


try:
    for d in (H + "/.cache", CONF, DATA, T + "/share/themes"): os.makedirs(d)
    shutil.copytree(ROOT + "/branding/desktop/theme", T + "/share/themes/G4"); open(T + "/spy.c", "w").write(SPY); shutil.copy(ROOT + "/browser/start.html", T + "/start.html")
    flags = shlex.split(subprocess.run("pkg-config --cflags --libs webkit2gtk-4.1 libxml-2.0", shell=True, capture_output=True, text=True).stdout)
    subprocess.run(["cc", "-O1", "-std=gnu11", "-w", f'-DANSWER="{ANSWER}"', f'-DFILTERS="{T}/none"', f'-DDEFAULT_START="file://{T}/start.html"', "-I", ROOT + "/browser", "-o", T + "/g4-browser", T + "/spy.c", ROOT + "/browser/reader.c", *flags, "-lm"], check=True)
    shutil.copytree(ROOT + "/apps/wm", T + "/wm"); subprocess.run("make -s clean; make -s -j2 CFLAGS=-O1", shell=True, cwd=T + "/wm", check=True, capture_output=True)
    open(T + "/fonts.conf", "w").write(f'<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd"><fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>{SHARE}/fonts/inter</dir><cachedir>{T}/fccache</cachedir></fontconfig>')
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}; env.update(HOME=H, XDG_DATA_DIRS=f"{T}/share:{SHARE}:/usr/local/share:/usr/share", FONTCONFIG_FILE=T + "/fonts.conf", WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", NO_AT_BRIDGE="1", GSETTINGS_BACKEND="memory", LC_ALL="C.UTF-8")
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start(); SITE = f"http://127.0.0.1:{server.server_port}"
    look(False); wm = subprocess.Popen([T + "/wm/g4-wm"], env=env, stdout=open(T + "/wm.log", "w"), stderr=subprocess.STDOUT); time.sleep(2)
    if PICTURES: os.makedirs(PICTURES, exist_ok=True); pictures(); raise SystemExit
    for part in PARTS: part()
finally:
    for p in (browser, wm):
        if p and p.poll() is None: p.kill()
    if (bad or sys.exc_info()[0] not in (None, SystemExit)) and os.path.exists(T + "/log"): print(open(T + "/log", errors="replace").read()[-1500:])
    shutil.rmtree(T, ignore_errors=True)
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
