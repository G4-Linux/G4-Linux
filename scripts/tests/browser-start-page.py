#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What the Browser opens with (browser/startpage.h): its start page or a page of the person's own, chosen in the settings window or written into settings.ini, good addresses and broken ones.
The bookmarks on the start page: which, how they're written, and that no website gets at them, whatever way it tries; how long a new tab takes with them; tabs that are blank.
"Import bookmarks…" with files good and bad (how they're read is browser-import.sh's), the menu when there are hundreds, and the window that has all of them.
The bookmarks bar: what fits, what's behind "»", and that there's nothing of it while it's off; that no more buttons are made than fit, whatever happens to the window and the bookmarks.
The menu on a screen with a menu bar and a Dock: as many bookmarks as leave room for everything else.
Bookmarks' icons: from the imported file and from the sites, that a site is asked once and only for a bookmarked page, that the page sees nothing of it, and what happens to a damaged file of them.
Renaming and removing a bookmark: from the bar, the menus and the window, in every window at once, names that aren't one line, a disk that can't be written.
Several or all removed together in the window, and one step back.
The real Browser with our window manager and theme on a virtual screen; a few lines around it say what its windows and tabs show.

  browser-start-page.py                     the checks, some ten minutes on a busy machine; on Linux with WebKitGTK, Xvfb, xdotool, a compiler, and the build root's fonts and icons if it's there
  browser-start-page.py PART                one part of them: opens_with, bookmarks, importing, bar, bar_room, menu_room, icons, renaming, together
  browser-start-page.py --pictures FOLDER [icons]   pictures of what it's about, or of bookmarks with icons only, light and dark
"""
import base64, http.server, json, os, re, shlex, shutil, signal, subprocess, sys, tempfile, threading, time
sys.dont_write_bytecode = True
PICTURES = os.path.abspath(sys.argv[2]) if sys.argv[1:2] == ["--pictures"] else ""
if "START_TEST" not in os.environ:
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, START_TEST="1")).returncode)
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); T = tempfile.mkdtemp(prefix="start-page-", dir=os.environ.get("TMPDIR", "/var/tmp")); bad = looked = 0; browser = wm = None
H = T + "/home"; CONF = H + "/.config/g4-browser"; INI = CONF + "/settings.ini"; DATA = H + "/.local/share/g4-browser"; ANSWER = T + "/answer"; SHARE = os.path.expanduser("~/work/buildroot-ppc/usr/share")

SPY = r"""#define _GNU_SOURCE
#define main browser_main
#include <webkit2/webkit2.h>
static int served;     /* so often one of the Browser's own pages was asked for */
#define webkit_uri_scheme_request_get_uri(r) (served++, webkit_uri_scheme_request_get_uri(r))
#ifdef NOT_ISOLATED    /* (what's left when WebKit doesn't keep the scheme apart) */
#define webkit_security_manager_register_uri_scheme_as_display_isolated(m, s) (void)(m)
#endif
#include "g4-browser.c"
#undef main
static void has(GObject *v, GAsyncResult *r, gpointer u) { g_autoptr(JSCValue) j = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(v), r, NULL); g_autofree char *s = j ? jsc_value_to_string(j) : g_strdup("?"); g_file_set_contents(ANSWER, s, -1, NULL); }
static gboolean page(gpointer u) { for (GList *l = views; l; l = l->next) if (in_front(l->data)) { g_autofree char *q = NULL; g_file_get_contents(ANSWER ".js", &q, NULL, NULL); webkit_web_view_evaluate_javascript(l->data, q, -1, NULL, NULL, NULL, (GAsyncReadyCallback)has, NULL); break; } return TRUE; }
static const char *said(const char *s) { static char *q[4]; static int n; n = (n + 1) % 4; g_free(q[n]); g_autofree char *v = g_utf8_make_valid(s ? s : "", -1); GString *o = g_string_new(NULL);
	for (char *c = v; *c; c++) { if (*c == '"' || *c == '\\') g_string_append_c(o, '\\'); if ((guchar)*c < 32) g_string_append_printf(o, "\\u%04x", *c); else g_string_append_c(o, *c); } return q[n] = g_string_free(o, FALSE); }
static void tell(GtkWidget *w, gpointer f)
{
	GtkAllocation a; int x = 0, y = 0;
	const char *t = GTK_IS_MENU_ITEM(w) ? gtk_menu_item_get_label(GTK_MENU_ITEM(w)) : GTK_IS_BUTTON(w) ? gtk_button_get_label(GTK_BUTTON(w)) : GTK_IS_LABEL(w) ? gtk_label_get_text(GTK_LABEL(w)) : GTK_IS_ENTRY(w) ? gtk_entry_get_text(GTK_ENTRY(w)) : "";
	if (!gtk_widget_get_window(w) || !gtk_widget_get_mapped(w)) return;
	gtk_widget_get_allocation(w, &a); gdk_window_get_origin(gtk_widget_get_window(w), &x, &y);
	fprintf(f, ",\n{\"kind\": \"%s\", \"text\": \"%s\", \"x\": %d, \"y\": %d, \"w\": %d, \"h\": %d, \"can\": %d, \"focus\": %d, \"active\": %d, \"on\": %d}", G_OBJECT_TYPE_NAME(w), said(t), x + (gtk_widget_get_has_window(w) ? 0 : a.x), y + (gtk_widget_get_has_window(w) ? 0 : a.y), a.width, a.height,
	        gtk_widget_is_sensitive(w), gtk_widget_has_focus(w), gtk_window_is_active(GTK_WINDOW(gtk_widget_get_toplevel(w))), GTK_IS_TOGGLE_BUTTON(w) ? gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)) : GTK_IS_CHECK_MENU_ITEM(w) ? gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(w)) : 0);
	if (GTK_IS_CONTAINER(w) && !WEBKIT_IS_WEB_VIEW(w)) gtk_container_forall(GTK_CONTAINER(w), tell, f);
}
static gboolean asked(gpointer u)
{
	FILE *f = fopen(ANSWER ".new", "w"); fprintf(f, "{\"served\": %d, \"tabs\": [", served);
	for (GList *l = g_list_last(views); l; l = l->prev) fprintf(f, "%s{\"uri\": \"%s\", \"title\": \"%s\", \"tab\": \"%s\", \"front\": %d}", l->next ? ", " : "", said(webkit_web_view_get_uri(l->data)), said(webkit_web_view_get_title(l->data)),
		said(gtk_label_get_text(g_object_get_data(l->data, "label"))), in_front(l->data));
	fprintf(f, "], \"made\": [[]"); for (GList *l = gtk_window_list_toplevels(); l; l = l->next) { Browser *b = GTK_IS_APPLICATION_WINDOW(l->data) ? g_object_get_data(l->data, "browser") : NULL; if (b && b->bar_row) { GList *k = gtk_container_get_children(GTK_CONTAINER(b->bar_row)); const char *c = ", ["; for (GList *i = k; i; i = i->next, c = ", ") { int w; gtk_widget_get_preferred_width(i->data, NULL, &w); fprintf(f, "%s%d", c, w); } fprintf(f, "]"); g_list_free(k); } }
	fprintf(f, "], \"widgets\": [{\"kind\": \"\", \"text\": \"\"}");
	for (GList *l = gtk_window_list_toplevels(); l; l = l->next) if (GTK_IS_BIN(l->data) && gtk_widget_get_mapped(l->data) && gtk_bin_get_child(l->data)) tell(gtk_bin_get_child(l->data), f);
	fprintf(f, "]}\n"); fclose(f); g_rename(ANSWER ".new", ANSWER); return TRUE;
}
static gboolean pastes(gpointer u) { g_autofree char *t = NULL; if (g_file_get_contents(ANSWER ".clip", &t, NULL, NULL)) for (GList *l = gtk_window_list_toplevels(); l; l = l->next) { GtkWidget *f = GTK_IS_DIALOG(l->data) ? gtk_window_get_focus(l->data) : NULL; if (f && GTK_IS_ENTRY(f)) gtk_entry_set_text(GTK_ENTRY(f), t); } return TRUE; }
int main(int argc, char **argv) { g_unix_signal_add(SIGWINCH, pastes, NULL); g_unix_signal_add(SIGUSR2, asked, NULL); g_unix_signal_add(SIGHUP, page, NULL); return browser_main(argc, argv); }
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
    asked = []; pages = {}; told = []

    def do_POST(s): Site.told.append(s.rfile.read(int(s.headers["Content-Length"])).decode(errors="replace")); s.send_response(204); s.end_headers()

    def do_GET(s):
        Site.asked.append(s.path); name = s.path.strip("/").split("?")[0]; body = Site.pages.get(name, f"<!DOCTYPE html><title>{name or 'home'}</title><p>{name}"); status, head = 200, {}
        if isinstance(body, tuple): body, status, head = body      # what it says, the status, more headers
        if name == "favicon.ico" and name not in Site.pages: body, status = "none", 404
        kind = "text/html; charset=utf-8" if isinstance(body, str) else "image/png"; body = body.encode() if isinstance(body, str) else body
        s.send_response(status); [s.send_header(k, v) for k, v in ({"Content-Type": kind} | head).items()]; s.send_header("Content-Length", str(len(body))); s.end_headers()
        try: s.wfile.write(body)
        except OSError: pass

    def log_message(s, *a): pass


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()
def key(*k): x("key", "--delay", 60, *k); time.sleep(.35)


def now():
    if os.path.exists(ANSWER): os.unlink(ANSWER)
    os.kill(browser.pid, signal.SIGUSR2); until(lambda: os.path.exists(ANSWER)); return json.load(open(ANSWER))


def page(ask="document.documentElement.outerHTML"):     # the page in front, as it is now
    open(ANSWER + ".js", "w").write(ask)
    if os.path.exists(ANSWER): os.unlink(ANSWER)
    os.kill(browser.pid, signal.SIGHUP); until(lambda: os.path.exists(ANSWER)); time.sleep(.1); return open(ANSWER).read()


def tabs(): return now()["tabs"]
def widgets(kind=None, text=None): return [w for w in now()["widgets"] if kind in (None, w["kind"]) and text in (None, w["text"])]
def click(w, button=1, dx=None): x("mousemove", w["x"] + (w["w"] // 2 if dx is None else dx), w["y"] + w["h"] // 2); time.sleep(.2); x("click", button); time.sleep(.5)
def front(name): x("windowactivate", "--sync", x("search", "--onlyvisible", "--name", name).split("\n")[-1]); time.sleep(.4)
def address(): return widgets("GtkEntry")[0]
def setting(k): m = re.search(rf"^{k}=(.*)$", open(INI).read() if os.path.exists(INI) else "", re.M); return m[1] if m else None
def main_menu(): click(max(widgets("GtkMenuButton"), key=lambda w: w["x"])); time.sleep(.4)


def start(*args, ini=None, marks=None, keep=False, program="g4-browser", **more):
    global browser
    if not keep:
        for d in (CONF, DATA): shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
        if ini: open(INI, "w").write(ini)
        if marks: open(DATA + "/bookmarks.tsv", "wb").write(b"".join(u.encode() + b"\t" + (t if isinstance(t, bytes) else t.encode()) + b"\n" for u, t in marks))
    browser = subprocess.Popen([T + "/" + program, *args], env=dict(env, **more), stdout=open(T + "/log", "a"), stderr=subprocess.STDOUT)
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
    click(r("A page of your own"), dx=20); until(lambda: setting("opens-with") == "home" and note()); ok(setting("opens-with") == "home" and len(note()) == 1, f"a page of your own, no address yet: {note()}")
    e = min((w for w in widgets("GtkEntry") if w["y"] > r("A page of your own")["y"]), key=lambda w: abs(w["x"] - r("A page of your own")["x"])); click(e); x("type", "--delay", 40, "no page"); time.sleep(1); ok(setting("home") == "no page" and len(note()) == 1, f"\"no page\": {note()}")
    key("ctrl+a"); x("type", "--delay", 40, "example.co.nz"); key("Escape"); time.sleep(.5); ok(setting("home") == "example.co.nz" and not widgets("GtkRadioButton"), "an address, and the window closed at once: it's written")
    key("ctrl+comma"); until(lambda: widgets("GtkRadioButton")); time.sleep(.8); ok(r("A page of your own")["on"] and any(w["text"] == "example.co.nz" for w in widgets("GtkEntry")) and not note(), "opened again it shows that")
    click(r("Its start page"), dx=20); ok(setting("opens-with") == "start", "the start page again"); click(widgets("GtkButton", "Use This Page")[0]); time.sleep(.8); ok(setting("home") == SITE + "/front" and setting("opens-with") == "home" and "# mine" in open(INI).read() and setting("jit") == "true", f"Use This Page: {setting('home')}, and the rest of the file is still there"); end()
    start(keep=True); ok(tabs()[0]["title"] == "front", "the next start opens it"); end()


SECRET = "https://kauri.example/secret"
HOSTILE = """<!DOCTYPE html><title>hostile</title><body style="margin: 0"><a href="g4-start:page" style="display: block; height: 40px">a link</a><a href="g4-start:page" target="_blank" style="display: block; height: 40px">a link to a new tab</a>
<div style="height: 40px" onclick="w = open('g4-start:page'); setTimeout(() => { let s = 'nothing'; try { s = w.document.documentElement.outerHTML } catch (e) {} say('window: ' + s) }, 1500)">a window</div><div style="height: 40px" onclick="location = 'g4-start:page'">itself</div>
<script>
const say = t => navigator.sendBeacon ? fetch("/told", {method: "POST", body: t}) : 0, at = "g4-start:page";
const add = (n, set) => { const e = document.createElement(n); Object.assign(e, set); e.onload = () => { let s = "loaded"; try { s = e.contentDocument.documentElement.outerHTML } catch (x) {} say(n + ": " + s) }; e.onerror = () => say(n + ": refused"); document.body.append(e) };
add("iframe", {src: at}); add("img", {src: at}); add("script", {src: at}); add("object", {data: at}); add("embed", {src: at}); add("link", {rel: "stylesheet", href: at}); add("video", {src: at});
fetch(at).then(r => r.text()).then(t => say("fetch: " + t), e => say("fetch: refused")); fetch(at, {mode: "no-cors"}).then(r => r.text()).then(t => say("no-cors: " + (t || "empty")), e => say("no-cors: refused"));
try { const q = new XMLHttpRequest; q.onload = () => say("xhr: " + q.responseText); q.onerror = () => say("xhr: refused"); q.open("GET", at); q.send() } catch (e) { say("xhr: refused") }
import(at).then(() => say("import: loaded"), e => say("import: refused")); setTimeout(() => say("done"), 2500)</script>"""


def bookmarks():
    print("-- the bookmarks on the start page", flush=True); names = [f"Place {i}" for i in range(1, 15)]
    start(); p = page(); ok("Hacker News" in p and "class=\"marks\"" not in p and "All bookmarks" not in p, "no bookmarks: the page as it is"); end()
    odd = [("https://a.example/?a=1&b=2", '<script>document.title = "ran"</script>'), ("https://b.example/\"onmouseover=\"document.title='ran'", '" onmouseover="document.title=1'), ("https://c.example/", "Tom &amp; <b>Jerry</b>"), ("javascript:alert(1)", "bad one"), ("file:///etc/passwd", "a file"), ("https://d.example/", b"caf\xe9 \x01"), ("http://e.example/", ""), ("https://f.example/", "Māori 日本語")]
    start(marks=odd); p = page(); m = re.search(r'<ul class="marks">.*?</ul>', p, re.S)[0]; ok(m.count("<a ") == 6 and "bad one" not in m and "etc/passwd" not in m, "only http and https addresses, six of eight"); ok("<script>" not in p and "<b>" not in p and " onmouseover" not in re.sub(r'"[^"]*"', '""', m) and tabs()[0]["title"] == "Start Page", "titles and addresses with HTML in them are words"); print("      " + " | ".join(re.findall(r'<a [^>]*>(.*?)</a>', m)))
    ok("Māori 日本語" in m and "&lt;b&gt;Jerry" in m and ">http://e.example/<" in m and "All bookmarks" not in p, "other alphabets, a title that's missing"); end()
    start(marks=[(f"https://place.example/{i}", n) for i, n in enumerate(names)]); p = page(); ok([n for n in names if f">{n}<" in p] == names[:12] and "All bookmarks are in the menu." in p, "fourteen: the first twelve, and where the others are"); end()
    start(SITE + "/one", marks=[(SITE + "/two", "Two")]); key("ctrl+d"); key("ctrl+t"); time.sleep(1); settled(); p = page(); ok(re.findall(r'<a [^>]*title="(\w+)"', p[p.index("marks"):])[:2] == ["Two", "one"], "bookmarked a moment ago: it's on the next new tab")
    end()
    start(marks=[(SITE + "/two", "Two")]); v = widgets("WebKitWebView")[0]; a = re.search(r"g4-start:page", tabs()[0]["uri"]); ok(bool(a), "its address: " + tabs()[0]["uri"]); at = lambda: [float(n) for n in page("var r = document.querySelector('.marks a').getBoundingClientRect(); (r.x + r.width / 2) + ' ' + (r.y + r.height / 2)").split()]
    px, py = at(); x("mousemove", int(v["x"] + px), int(v["y"] + py)); time.sleep(.3); x("click", 2); time.sleep(1.2); settled(); ok([t["title"] for t in tabs()] == ["Start Page", "two"] and tabs()[0]["front"], "a middle click on its link: a new tab"); v = widgets("WebKitWebView")[0]
    x("mousemove", int(v["x"] + px), int(v["y"] + py)); time.sleep(.3); x("click", 1); time.sleep(1.2); settled(); ok(tabs()[0]["title"] == "two", "its link opens the page"); key("ctrl+bracketleft"); ok(until(lambda: tabs()[0]["title"] == "Start Page", 8) and "marks" in page() and address()["text"] == "", "Back: the start page, with the bookmarks"); key("ctrl+r"); time.sleep(1); settled(); ok("marks" in page(), "loaded again: the same"); end()
    os.makedirs(CONF, exist_ok=True); start(marks=[(SECRET, "Secret")]); end(); open(CONF + "/start.html", "w").write("<!DOCTYPE html><title>My own</title><!-- bookmarks -->"); start(keep=True); ok(tabs()[0]["title"] == "My own" and tabs()[0]["uri"].startswith("file://") and "Secret" not in page() and address()["text"] == "", "somebody's own start.html: left as it is"); end(); os.unlink(CONF + "/start.html")

    for program, what in (("g4-browser", "a website that wants to see it"), ("not-isolated", "the same if WebKit didn't keep the scheme apart")):
        print("-- " + what, flush=True); Site.pages["hostile"] = HOSTILE; Site.told.clear(); start(SITE + "/hostile", marks=[(SECRET, "Secret")], program=program); until(lambda: "done" in Site.told, 20); before = now()["served"]
        v = widgets("WebKitWebView")[0]
        for row in range(4):
            x("mousemove", v["x"] + 40, v["y"] + 40 * row + 20); time.sleep(.2); x("click", 1); time.sleep(2.2)
            for t in tabs()[1:]: key("ctrl+w") if t["front"] and t["title"] != "hostile" else None
        told = [t for t in Site.told if t != "done"]; print("      " + ", ".join(sorted(t[:40] for t in told)), flush=True)
        ok(len(told) >= 6 and not any("Secret" in t or "secret" in t for t in told), f"{len(told)} ways: it never had the list")
        if program == "g4-browser": ok(now()["served"] == 0, "and the Browser wasn't even asked for the page"); t = tabs(); ok(not any("g4-start" in i["uri"] for i in t), f"nor did its links and windows lead there: {[(i['uri'], i['title']) for i in t]}")
        end()

    print("-- how long a new tab takes, from asking for the page until it's there", flush=True); took = {}
    for what in ("the file, as before", "no bookmarks", "twelve bookmarks") * 3:
        open(T + "/log", "w").close(); start(SITE + "/first", ini="", marks=[(f"https://place.example/{i}", n) for i, n in enumerate(names)] if what.startswith("tw") else None, G_MESSAGES_DEBUG="all")
        if what.startswith("the file"): end(); shutil.copy(ROOT + "/browser/start.html", CONF + "/start.html"); open(T + "/log", "w").close(); start(SITE + "/first", keep=True, G_MESSAGES_DEBUG="all")
        for _ in range(6): key("ctrl+t"); time.sleep(1.2)
        end(); t = {}
        for l in open(T + "/log", errors="replace"):
            m = re.search(r"(\d+):(\d+):([\d.]+): (begins to load|has loaded): (\S+start\S*)", l)
            if m: t.setdefault(m[4], []).append(int(m[1]) * 3600 + int(m[2]) * 60 + float(m[3]))
        took.setdefault(what, []).extend(round((b - a) * 1000) for a, b in zip(t.get("begins to load", []), t.get("has loaded", [])))
    mid = {w: sorted(v)[len(v) // 2] if v else 9999 for w, v in took.items()}
    for w, v in took.items(): print(f"      {w}: {mid[w]} ms in the middle of {len(v)}, {min(v)} to {max(v)}")
    ok(mid["twelve bookmarks"] <= mid["the file, as before"] * 1.5 + 20, "with the bookmarks it takes no longer (half as long again is the limit: the machine may be busy)")

    print("-- blank tabs", flush=True); start(marks=[(SECRET, "Secret")]); key("ctrl+comma"); until(lambda: widgets("GtkCheckButton", "New tabs are blank")); time.sleep(.6); click(widgets("GtkCheckButton", "New tabs are blank")[0], dx=20); ok(setting("new-tabs") == "blank", "chosen in the settings"); key("Escape"); time.sleep(.4)
    key("ctrl+t"); time.sleep(1.2); t = tabs()[-1]; ok(t["uri"] == "g4-start:blank" and t["tab"] == "New tab" and address()["text"] == "" and address()["focus"] and "Secret" not in page(), f"a new tab: {t}"); end()
    start(keep=True); ok(tabs()[0]["title"] == "Start Page", "the next start opens the start page all the same"); key("ctrl+t"); time.sleep(1); ok(tabs()[-1]["uri"] == "g4-start:blank", "and a new tab is blank"); end()


HEAD = '<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<META HTTP-EQUIV="Content-Type" CONTENT="text/html; charset=UTF-8">\n<TITLE>Bookmarks</TITLE>\n<H1>Bookmarks</H1>\n<DL><p>\n'
def exported(many): return HEAD + "".join(f'    <DT><A HREF="https://place.example/{i}" ADD_DATE="1700000000" ICON="data:image/png;base64,{"A" * 400}">Place number {i}</A>\n' for i in range(many)) + "</DL><p>\n"
def saved(): return open(DATA + "/bookmarks.tsv", encoding="utf-8").read().splitlines() if os.path.exists(DATA + "/bookmarks.tsv") else []


def give(name, text=None):     # Import bookmarks… in the menu, and the file's name typed into the chooser
    if text is not None: open(T + "/" + name, "wb").write(text if isinstance(text, bytes) else text.encode())
    main_menu(); click(widgets("GtkMenuItem", "Import bookmarks…")[0]); until(lambda: x("search", "--onlyvisible", "--name", "^Import Bookmarks$")); time.sleep(.8)
    x("type", "--delay", 15, T + "/" + name); time.sleep(.5); key("Return"); time.sleep(1); h = [w["text"] for w in widgets("GtkLabel") if re.search("imported|already|bookmarks\\.$|websites in|couldn’t|8 MB|Export your", w["text"])]; return h


def importing():
    print("-- bookmarks from another browser", flush=True); start(SITE + "/front", marks=[("https://place.example/3", "Mine"), (SITE + "/two", "Two")])
    h = give("bookmarks.html", exported(400)); ok(h == ["399 bookmarks were imported.", "1 was there already."], f"a file with 400: {h}"); key("Return"); s = saved(); ok(len(s) == 401 and s[0].endswith("\tMine") and s[2] == "https://place.example/0\tPlace number 0", "those from before are first, with their titles, then the file's in its order")
    h = give("bookmarks.html"); ok(h == ["No bookmarks were imported.", "400 were there already."] and len(saved()) == 401, f"the same file again: {h}"); key("Return")
    for name, text, says in (("page.html", "<!DOCTYPE html><a href='https://x.example/'>x</a>", "This isn’t a file of bookmarks."), ("empty.html", "", "This isn’t a file of bookmarks."), ("none.html", HEAD + "<A HREF='javascript:1'>x</A></DL>", "No bookmarks were imported."), ("large.html", HEAD + "x" * (8 << 20), "This file couldn’t be read."), ("noise.html", os.urandom(50000), "This isn’t a file of bookmarks.")):
        h = give(name, text); ok(h[:1] == [says] and len(saved()) == 401, f"{name}: {' '.join(h)}"); key("Return")
    print("-- the menu, and the window with all of them", flush=True); t = time.time(); main_menu(); m = [w["text"] for w in widgets("GtkMenuItem")]; a = m.index("Bookmark this page"); ok(m[a + 1:a + 11] == ["Mine", "Two"] + [f"Place number {i}" for i in (0, 1, 2, 4, 5, 6)] + ["All 401 bookmarks…", "Import bookmarks…"], "the menu has eight, and one that leads to all 401")
    click(widgets("GtkMenuItem", "All 401 bookmarks…")[0]); until(lambda: widgets("GtkTreeView")); time.sleep(.5); ok(bool(widgets("GtkTreeView")), "the window opens"); x("type", "--delay", 40, "NUMBER 39"); time.sleep(1); v = widgets("GtkTreeView")[0]
    click(dict(v, y=v["y"] + 30, h=20)); key("Delete"); s = saved(); ok(len(s) == 400 and not any(l.startswith("https://place.example/39\t") for l in s), "\"NUMBER 39\" looked for, the first one found removed: 400")
    n = len(tabs()); key("Return"); time.sleep(1.5); ok("place.example/390" in tabs()[0]["uri"] + str(address()["text"]) and len(tabs()) == n, "Return opens the next one in the tab in front")
    end(); start(keep=True); p = page(); ok(">Mine<" in p and "All bookmarks are in the menu." in p, "the start page has them"); end()


def bar():
    print("-- the bookmarks bar", flush=True); names = [f"Place number {i}" for i in range(20)]; many = [(f"{SITE}/{i}", n) for i, n in enumerate(names)]; many[1] = (SITE + "/1", "A title that is much too long for a button on a bar")
    on = lambda: [w["text"] for w in widgets("GtkButton") if w["text"].startswith(("Place number", "A title"))]; more = lambda: widgets("GtkButton", "»")[0]
    start(SITE + "/front", marks=many); ok(not on() and not widgets("GtkButton", "»") and setting("bar") is None, "off at first, and there's nothing of it"); page_at = widgets("WebKitWebView")[0]["y"]
    main_menu(); click(widgets("GtkCheckMenuItem", "Show bookmarks bar")[0]); time.sleep(.6); s = on(); wide = widgets("GtkNotebook")[0]; last = [w for w in widgets("GtkButton") if w["text"] == s[-1]][0]
    ok(setting("bar") == "true" and 4 < len(s) < 20 and s == [t for _, t in many][:len(s)] and last["x"] + last["w"] <= more()["x"], f"chosen in the menu: {len(s)} of 20 fit, whole, in one row"); ok(widgets("WebKitWebView")[0]["y"] - page_at < 34 and wide["w"] == 960, f"it takes {widgets('WebKitWebView')[0]['y'] - page_at} lines, and the window is as wide as it was")
    ok(widgets("GtkButton", many[1][1])[0]["w"] < 200, "a long title is cut"); click(widgets("GtkButton", "Place number 2")[0]); time.sleep(1); ok([t["title"] for t in tabs()] == ["2"], "a click: in the tab in front")
    click(widgets("GtkButton", "Place number 3")[0], 2); time.sleep(1.5); t = tabs(); ok([i["title"] or i["tab"] for i in t][0] == "2" and len(t) == 2 and t[0]["front"], "a middle click: a new tab behind it"); w = widgets("GtkButton", "Place number 4")[0]
    for k in ("ctrl", "super"): x("keydown", k); click(w); x("keyup", k); time.sleep(.8)
    ok(len(tabs()) == 4 and tabs()[0]["front"], "with Ctrl or Command held: the same"); click(more()); time.sleep(.5); m = [w["text"] for w in widgets("GtkMenuItem")]; ok(m == names[len(s):] if 20 - len(s) <= 9 else m == names[len(s):][:8] + ["All 20 bookmarks…"], f"\"»\" has the others: {m[0]} to {m[-1]}"); click(widgets("GtkMenuItem", m[1])[0]); time.sleep(1); ok(tabs()[0]["title"] == names[len(s) + 1].split()[-1], "and opens them")
    win = x("search", "--onlyvisible", "--class", "g4-browser").split()[-1]; x("windowsize", win, 560, 500); time.sleep(1); n = on(); ok(2 <= len(n) < len(s) and widgets("GtkNotebook")[0]["w"] == 560, f"a narrower window: {len(n)} fit"); x("windowsize", win, 960, 660); time.sleep(1); ok(on() == s, "wider again: as before")
    key("ctrl+l"); x("type", SITE + "/new"); key("Return"); time.sleep(1.2); end(); start(SITE + "/new", marks=many[:3], ini="[bookmarks]\nbar=true\n"); ok(len(on()) == 3 and not more()["can"], "switched on in settings.ini, three bookmarks: no \"»\"")
    key("ctrl+d"); time.sleep(.5); ok(bool(widgets("GtkButton", "new")), "a page is bookmarked: it's on the bar at once"); subprocess.run([T + "/g4-browser"], env=env, timeout=30, capture_output=True); time.sleep(2); ok(len(widgets("GtkButton", "new")) == 2, "a second window has one too"); main_menu(); click(widgets("GtkCheckMenuItem", "Show bookmarks bar")[-1]); time.sleep(.6); ok(not on() and setting("bar") == "false", "switched off: gone from both"); end()
    start(SITE + "/front", ini="[bookmarks]\nbar=true\n"); ok(bool(widgets("GtkLabel", "The pages you bookmark are shown here.")), "no bookmarks yet: it says what it's for"); end()


def bar_room():     # buttons are made as there's room for them
    print("-- no more buttons than fit", flush=True); names = [("Some words for number %d" if i % 7 == 3 else "Nr %d") % i for i in range(40)]; many = [(f"{SITE}/{i}", n) for i, n in enumerate(names)]; made = lambda: now()["made"][1:]
    def on(): return [w for w in sorted(widgets("GtkButton"), key=lambda w: w["x"]) if w["text"].startswith(("Nr", "Some words", "Other"))]
    def fine(all_of, what, fresh=False):      # the first ones, whole; the next one has no room; "»" is there if there are others; when it's filled anew one more is made than is seen, at most
        s = on(); more = widgets("GtkButton", "»")[0]; k = len(s); said = [t for _, t in marks_now()]; wide = max(w["x"] + w["w"] for w in s); m = made()[0]; good = [w["text"] for w in s] == said[:k] and wide <= more["x"] and more["can"] == (k < len(said)) and k <= len(m) and (len(m) <= k + 1 or not fresh)
        full = k in (len(said), 30) or (k < len(m) and wide + m[k] > more["x"]); return ok(good and full and (all_of is None or k == all_of), f"{what}: {k} on the bar, {len(m)} made, up to {wide} of {more['x']}" + (f", and the next one needs {m[k]}" if k < len(m) else ""))
    marks_now = lambda: [l.split("\t") for l in saved()]
    start(SITE + "/front", marks=many, ini=BAR); win = x("search", "--onlyvisible", "--class", "g4-browser").split()[-1]; fine(None, "as it opens", True); first = len(on())
    def wide(w): x("windowsize", win, w, 500); time.sleep(.7)
    wide(1020); fine(None, "wider", True); most = len(on()); ok(most > first, f"{first}, then {most}")
    for w in (440, 1000, 700, 701, 730, 760, 520, 900, 480, 1020): wide(w); fine(most if w == 1020 else None, f"{w} wide")
    for w in range(500, 1020, 8): x("windowsize", win, w, 500)
    time.sleep(.8); fine(None, "drawn wider bit by bit"); wide(1020); fine(most, "and all the way")
    click(widgets("GtkButton", "»")[0]); time.sleep(.4); m = [w["text"] for w in widgets("GtkMenuItem")]; ok(m == names[most:most + 8] + ["All 40 bookmarks…"], f"\"»\" goes on where the bar ends: {m[0]}"); key("Escape")
    print("-- and the bookmarks change", flush=True); click(on()[3], 3); click(widgets("GtkMenuItem", "Rename…")[0]); time.sleep(.5); key("ctrl+a"); x("type", "Nr x"); key("Return"); time.sleep(.6); fine(None, "a long title made short", True); ok(len(on()) > most, "there's room for another")
    click(on()[2], 3); click(widgets("GtkMenuItem", "Remove")[0]); time.sleep(.6); fine(None, "one removed", True); ok(on()[2]["text"] == "Nr x" and len(saved()) == 39, "the next one is in its place")
    click(on()[0], 3); click(widgets("GtkMenuItem", "Rename…")[0]); time.sleep(.5); key("ctrl+a"); x("type", "Other words, and so many that nobody would read them"); key("Return"); time.sleep(.6); fine(None, "a short title made very long", True); ok(on()[0]["w"] < 200, "it's cut")
    key("ctrl+l"); x("type", SITE + "/new"); key("Return"); time.sleep(1.2); n = len(on()); key("ctrl+d"); time.sleep(.6); ok(len(saved()) == 40 and len(on()) == n and len(made()[0]) <= n + 1, "a page is bookmarked: it's behind \"»\", and no button is made for it"); subprocess.run([T + "/g4-browser"], env=env, timeout=30, capture_output=True); time.sleep(2)
    ok(len(made()) == 2 and all(len(i) < 20 for i in made()), f"a second window: {[len(i) for i in made()]} made"); end()
    start(SITE + "/front", marks=[(f"{SITE}/{i}", "ab"[i % 2]) for i in range(60)], ini=BAR); win = x("search", "--onlyvisible", "--class", "g4-browser").split()[-1]; wide(1020); n = len([w for w in widgets("GtkButton") if w["text"] in "ab" and w["text"]]); ok(15 < n <= 30 and n <= len(made()[0]) <= min(n + 1, 30) and widgets("GtkButton", "»")[0]["can"], f"sixty with one letter: {n}, and \"»\""); end()
    start(SITE + "/front", ini=BAR); none = lambda: bool(widgets("GtkLabel", "The pages you bookmark are shown here.")); ok(none() and not widgets("GtkButton", "»")[0]["can"], "none yet: a line of words"); key("ctrl+d"); time.sleep(.6); ok(not none() and len(saved()) == 1 and len(made()[0]) == 1 and bool(widgets("GtkButton", saved()[0].split("\t")[1])), "the first one: its button, and the words are gone"); key("ctrl+d"); time.sleep(.6); ok(none() and not saved() and len(made()[0]) == 1, "removed again: the words are back")
    main_menu(); click(widgets("GtkCheckMenuItem", "Show bookmarks bar")[0]); time.sleep(.5); key("ctrl+d"); time.sleep(.4); main_menu(); click(widgets("GtkCheckMenuItem", "Show bookmarks bar")[0]); time.sleep(.6); ok(len(made()[0]) == 1 and not none() and not widgets("GtkButton", "»")[0]["can"], "switched off, bookmarked, and on again in a window that's there already"); end()


STRUT = r"""#include <gtk/gtk.h>
#include <stdlib.h>
int main(int c, char **v)      /* a menu bar, a Dock below and one at the left, so many lines each */
{
	gtk_init(&c, &v); GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL); long s[12] = { atoi(v[3]), 0, atoi(v[1]), atoi(v[2]), 0, atoi(v[3]) ? 767 : 0, 0, 0, 0, atoi(v[1]) ? 1023 : 0, 0, atoi(v[2]) ? 1023 : 0 };
	gtk_window_set_type_hint(GTK_WINDOW(w), GDK_WINDOW_TYPE_HINT_DOCK); gtk_window_set_default_size(GTK_WINDOW(w), 8, 8); gtk_widget_realize(w); gdk_property_change(gtk_widget_get_window(w), gdk_atom_intern("_NET_WM_STRUT_PARTIAL", FALSE), gdk_atom_intern("CARDINAL", FALSE), 32, GDK_PROP_MODE_REPLACE, (guchar *)s, 12); gtk_widget_show(w); gtk_main(); return 0;
}
"""


def edges(top, low, left):      # a program that keeps so many lines of the screen for itself
    if not os.path.exists(T + "/strut"): open(T + "/strut.c", "w").write(STRUT); subprocess.run(f"cc -w -o {T}/strut {T}/strut.c $(pkg-config --cflags --libs gtk+-3.0)", shell=True, check=True)
    p = subprocess.Popen([T + "/strut", str(top), str(low), str(left)], env=env); time.sleep(1); return p


def menu_room():     # beside a menu bar and a Dock
    print("-- the menu on a screen that isn't all free", flush=True); many = [(f"{SITE}/{i}", f"Place number {i}") for i in range(30)]; found = {}
    for top, low, left in ((0, 0, 0), (22, 0, 0), (22, 53, 0), (22, 53, 80), (22, 0, 80), (22, 90, 0), (22, 128, 0), (22, 300, 0)):
        dock = edges(top, low, left); start(SITE + "/front", marks=many)
        for again in (False, True):      # (the first time the menu opens, and the next)
            main_menu(); time.sleep(.3); w = sorted((w for k in ("GtkMenuItem", "GtkCheckMenuItem", "GtkSeparatorMenuItem") for w in widgets(k)), key=lambda w: w["y"]); n = len([i for i in w if i["text"].startswith("Place")]); a, b = w[0]["y"], w[-1]["y"] + w[-1]["h"]; key("Escape")
            row = w[0]["h"]; whole = a >= top and b <= 768 - low; found[top, low, left] = n; ok([i["text"] for i in w if "All 30" in i["text"]] == ["All 30 bookmarks…"] and (whole or n == 3) and (n == 8 or b - a + row + 12 > 768 - top - low or n == 3) and 3 <= n <= 8 and w[-1]["text"].startswith("About"), f"{top} lines above, {low} below, {left} at the left: {n} bookmarks, from {a} to {b}")
        end(); dock.terminate(); dock.wait()
    ok(found[22, 53, 0] == found[22, 53, 80] < 8 and found[22, 0, 80] == found[22, 0, 0] and found[22, 300, 0] == 3 and found[0, 0, 0] == 8, f"a Dock at the side or hidden leaves more room: {found}")


def png(colour, side=16, shape="square", words=""):     # a small picture, made up
    r = round(side * .22); draw = f"roundrectangle 0,0 {side - 1},{side - 1} {r},{r}" if shape == "square" else f"circle {side / 2 - .5},{side / 2 - .5} {side / 2 - .5},0"
    return subprocess.run(["convert", "-size", f"{side}x{side}", "xc:none", "-fill", colour, "-draw", draw, *(["-fill", "white", "-font", SHARE + "/fonts/inter/Inter-Bold.ttf", "-pointsize", str(round(side * .8)), "-gravity", "center", "-annotate", "+0+0", words] if words and os.path.exists(SHARE + "/fonts/inter/Inter-Bold.ttf") else []), "PNG32:-"], capture_output=True, check=True).stdout


def with_icons(marks, icons):     # an exported file: marks as (address, title), icons: address: PNG
    return HEAD + "".join(f'    <DT><A HREF="{u}" ADD_DATE="1700000000"' + (f' ICON="data:image/png;base64,{base64.b64encode(icons[u]).decode()}"' if u in icons else "") + f">{t}</A>\n" for u, t in marks) + "</DL><p>\n"


def points():     # bookmark-icons as it is: address: the colour in the middle, "a8c0ff"
    f = DATA + "/bookmark-icons"; d = open(f, "rb").read() if os.path.exists(f) else b""; head = d.split(b"\n")[0]
    if not head: return {}
    n, size = map(int, head.split()[-2:]); at = len(head) + 1; names = d[at:at + size].decode().split("\n")[:-1]; assert len(names) == n and len(d) == at + size + n * 1024, "the file isn't whole"
    return {u: "%06x" % (int.from_bytes(d[at + size + i * 1024 + (8 * 16 + 8) * 4:][:4], sys.byteorder) & 0xffffff) for i, u in enumerate(names)}
def seen(w, dx=16): return subprocess.run(["import", "-window", "root", "-crop", f"1x1+{w['x'] + dx}+{w['y'] + w['h'] // 2}", "+repage", "-depth", "8", "-format", "%[hex:p{0,0}]", "info:-"], capture_output=True, text=True).stdout.strip()[:6].lower() or subprocess.run(["import", "-window", "root", "-crop", f"1x1+{w['x'] + dx}+{w['y'] + w['h'] // 2}", "+repage", "-depth", "8", "rgb:-"], capture_output=True).stdout.hex()
BAR = "[bookmarks]\nbar=true\n"
def icon_asked(): return [a for a in Site.asked if "icon" in a]


def icons():
    print("-- icons from the imported file", flush=True); P = "https://place.example/"; marks = [(P + "red", "Red"), (P + "blue", "Blue"), (P + "none", "None"), (P + "bad", "Bad"), (P + "huge", "Huge")]
    given = {P + "red": png("#e00000", 32), P + "blue": png("#0000e0"), P + "bad": b"\x89PNG broken", P + "huge": png("#00e000", 300)}; text = with_icons(marks, given)
    start(SITE + "/front", ini=BAR); h = give("icons.html", text); ok(h == ["5 bookmarks were imported."], f"five bookmarks, four icons, two of them good: {h}"); key("Return"); x("mousemove", 5, 700); time.sleep(.6); p = points(); ok(p == {P + "red": "e00000", P + "blue": "0000e0"}, f"those two are kept: {p}")
    b = lambda t: widgets("GtkButton", t)[0]; ok(seen(b("Red")) == "e00000" and seen(b("Blue")) == "0000e0", f"and drawn on the bar: {seen(b('Red'))}, {seen(b('Blue'))}"); ok(b("Red")["w"] - b("Bad")["w"] > 10 and saved() == [f"{u}\t{t}" for u, t in marks], "one without has no gap, and bookmarks.tsv is as it always was")
    key("ctrl+t"); time.sleep(1.2); settled(); a = page("[...document.querySelectorAll('ul.marks a')].map(a => { const i = a.querySelector('img'); return i ? i.naturalWidth + (i.complete ? '' : '?') : '-' }).join(' ')"); ok(a == "16 16 - - -", f"the start page has them too: {a}")
    main_menu(); m = widgets("GtkMenuItem"); at = lambda t: next(w for w in m if w["text"] == t); left = lambda t: next(w["x"] for w in now()["widgets"] if w["kind"] == "GtkAccelLabel" and w["text"] == t); ok(left("None") == left("Red") == left("Import bookmarks…") + 22, "in the menu the names are in line"); key("Escape"); end()
    start(keep=True); x("mousemove", 5, 700); time.sleep(.5); ok(seen(b("Red")) == "e00000", "they're there after a start"); end()
    print("-- the same file again, after a Browser that threw the icons away", flush=True); os.unlink(DATA + "/bookmark-icons"); start(SITE + "/front", keep=True); h = give("icons.html"); ok(h == ["No bookmarks were imported.", "5 were there already. 2 of them have their icons now."] and len(points()) == 2, f"{h}"); key("Return"); x("mousemove", 5, 700); time.sleep(.5); ok(seen(b("Blue")) == "0000e0", "at once, on the bar"); end()
    whole = open(DATA + "/bookmark-icons", "rb").read(); print("-- a damaged file of icons", flush=True)
    for what, d in (("half of it", whole[:len(whole) // 2]), ("empty", b""), ("something else", os.urandom(5000)), ("far too many", whole.replace(b" 2 ", b" 4000000000 ", 1)), ("no names", whole.replace(b"\n", b" ", 2)), ("another byte order", whole.replace(b"little" if sys.byteorder == "little" else b"big", b"big" if sys.byteorder == "little" else b"little", 1))):
        open(DATA + "/bookmark-icons", "wb").write(d); start(SITE + "/front", keep=True); n = b("Red"); ok(browser.poll() is None and n["w"] == b("Bad")["w"] or abs(n["w"] - b("Bad")["w"]) < 6, f"{what}: no icons, and that's all"); end()

    print("-- icons from the sites", flush=True); Site.asked.clear(); L = '<!DOCTYPE html><title>%s</title>%s<p>words'; other = SITE.replace("127.0.0.1", "localhost"); trap = """<script>for (const [o, n] of [[window, "fetch"], [window, "createImageBitmap"], [window, "btoa"], [document, "querySelectorAll"], [HTMLCanvasElement.prototype, "getContext"], [CanvasRenderingContext2D.prototype, "getImageData"], [Array.prototype, "push"]]) { const f = o[n]; o[n] = function () { if (n != "push") navigator.sendBeacon("/told", n); return f.apply(this, arguments) } }</script>"""
    svg = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"><rect width="10" height="10" fill="#008080"/></svg>'; strict = {"Content-Security-Policy": "default-src 'none'; style-src 'none'"}
    Site.pages.update({"favicon.ico": png("#808000", 32), "icon-a.png": png("#e00000", 32), "icon-b.png": png("#00e000", 180), "icon.svg": (svg, 200, {"Content-Type": "image/svg+xml"}), "icon-large.png": os.urandom(70000), "icon-far.png": (png("#e000e0"), 200, {"Access-Control-Allow-Origin": "*"}), "icon-bad.png": b"\x89PNG broken",
        "linked": L % ("linked", '<link rel="apple-touch-icon" href="/icon-b.png"><link rel="icon" sizes="192x192" href="/icon-b.png"><link rel="shortcut icon" sizes="32x32" href="/icon-a.png">' + trap), "bare": L % ("bare", ""), "drawn": L % ("drawn", '<link rel=icon type="image/svg+xml" href="/icon.svg">'),
        "large": L % ("large", '<link rel=icon href="/icon-large.png">'), "broken": L % ("broken", '<link rel=icon href="/icon-bad.png">'), "far": L % ("far", f'<link rel=icon href="{other}/icon-far.png">'), "closed": L % ("closed", f'<link rel=icon href="{other}/icon-a.png">'), "strict": (L % ("strict", '<link rel=icon href="/icon-a.png">'), 200, strict), "strict-drawn": (L % ("strict-drawn", '<link rel=icon href="/icon.svg">'), 200, strict),
        "missing": (L % ("missing", '<link rel=icon href="/icon-a.png">'), 404, {}), "moved": ("", 302, {"Location": "/linked"}), "away": ("", 302, {"Location": other + "/linked"}), "plain": L % ("plain", '<link rel=icon href="/icon-a.png">'), "later": L % ("later", '<link rel=icon href="/icon-a.png">')})
    want = {"linked": ("e00000", 1, "a link: the smallest that's large enough"), "bare": ("808000", 1, "no link: the site's own at the top"), "drawn": ("008080", 1, "an SVG"), "large": ("808000", 2, "larger than 64 KB: the one at the top"), "broken": ("808000", 2, "broken: the same"), "far": ("e000e0", 1, "from another server that allows it"), "closed": ("808000", 2, "from one that doesn't: the one at the top"),
            "strict": ("e00000", 1, "a page that allows itself nothing"), "strict-drawn": ("808000", 2, "the same with an SVG, which such a page can't draw: the one at the top"), "missing": (None, 0, "a page that isn't there: not asked"), "moved": ("e00000", 1, "an address that leads to another page of the site"), "away": (None, 0, "one that leads to another site")}
    start(SITE + "/front", ini=BAR, marks=[(f"{SITE}/{n}", n.title()) for n in want]); Site.told.clear(); time.sleep(2.5); ok(not icon_asked(), "a bar with twelve bookmarks and a page that isn't one: nobody is asked")
    for n, (colour, requests, what) in want.items():
        Site.asked.clear(); key("ctrl+l"); x("type", "--delay", 5, f"{SITE}/{n}"); key("Return"); until(lambda: f"/{n}" in Site.asked); time.sleep(3); a = icon_asked();
        until(lambda: points().get(f"{SITE}/{n}") == colour, 7); p = points().get(f"{SITE}/{n}"); ok(p == colour and len(a) == requests, f"{what}: {p}, asked for {a}")
    ok(not Site.told, f"and the page's own scripts noticed nothing of it: {sorted(set(Site.told))}"); x("mousemove", 5, 700); time.sleep(.4); ok(seen(b("Linked")) == "e00000", "it's on the bar"); Site.asked.clear(); key("ctrl+l"); x("type", f"{SITE}/linked"); key("Return"); time.sleep(3); key("ctrl+l"); x("type", f"{SITE}/missing"); key("Return"); time.sleep(3); key("ctrl+l"); x("type", f"{SITE}/plain"); key("Return"); time.sleep(3); ok(not icon_asked(), "a second visit, and a page that isn't bookmarked: nobody is asked")
    Site.asked.clear(); key("ctrl+d"); until(lambda: points().get(SITE + "/plain"), 9); ok(points().get(SITE + "/plain") == "e00000" and icon_asked() == ["/icon-a.png"], "bookmarked now: its icon comes"); key("ctrl+d"); until(lambda: SITE + "/plain" not in points(), 9); ok(SITE + "/plain" not in points() and len(saved()) == 12, "no bookmark any more: nor an icon, on the disk either")
    n = len(points()); key("ctrl+l"); x("type", f"{SITE}/later"); key("Return"); time.sleep(1); settled(); key("ctrl+d"); time.sleep(3); key("ctrl+w"); until(lambda: browser.poll() is not None, 8); ok(browser.poll() is not None and len(points()) == n + 1, "closed a moment later: it's written before"); end() if browser.poll() is None else None
    start(SITE + "/front", ini=BAR + "[start]\nopens-with=start\n", marks=[(SITE, "Home")]); Site.asked.clear(); click(b("Home")); until(lambda: points(), 9); ok(points() == {SITE: "808000"} and icon_asked() == ["/favicon.ico"], f"a bookmark without the last stroke, as some browsers write them: {points()}"); end()


def renaming():
    three = [(SITE + "/one", "One"), (SITE + "/two", "Two"), (SITE + "/three", "Three")]; b = lambda t: sorted(widgets("GtkButton", t), key=lambda w: -w["active"]); field = lambda: next(w for w in widgets("GtkEntry") if w["focus"]); items = lambda: [w["text"] for w in widgets("GtkMenuItem")]
    def rename(to): until(lambda: x("search", "--onlyvisible", "--name", "^Rename Bookmark$")); time.sleep(.5); was = field()["text"]; key("ctrl+a"); (x("type", "--delay", 15, to) if to else key("BackSpace")); time.sleep(.3); key("Return"); time.sleep(.6); return was
    print("-- a bookmark's name, from the bar", flush=True); start(SITE + "/front", ini=BAR, marks=three); subprocess.run([T + "/g4-browser"], env=env, timeout=30, capture_output=True); time.sleep(2); click(b("Two")[0], 3); ok(items() == ["Open in new tab", "Rename…", "Remove"], f"a right click: {items()}")
    click(widgets("GtkMenuItem", "Rename…")[0]); was = rename("Second"); ok(was == "Two" and saved()[1] == SITE + "/two\tSecond" and len(b("Second")) == 2 and not b("Two"), "it has the old name in it; the new one is on the disk and in both windows"); p = os.stat(DATA + "/bookmarks.tsv").st_ino
    click(b("Second")[0], 3); click(widgets("GtkMenuItem", "Rename…")[0]); time.sleep(.6); key("ctrl+a"); x("type", "No"); key("Escape"); time.sleep(.5); ok(saved()[1].endswith("\tSecond") and os.stat(DATA + "/bookmarks.tsv").st_ino == p, "Escape: as it was, and nothing written")
    open(ANSWER + ".clip", "w", newline="").write("a\tb\nc\r\nd  e\u2028f\x01 " + "x" * 400)      # (put into the field by the lines around the Browser: nobody can type that)
    click(b("Second")[0], 3); click(widgets("GtkMenuItem", "Rename…")[0]); until(lambda: x("search", "--onlyvisible", "--name", "^Rename Bookmark$")); time.sleep(.5); browser.send_signal(signal.SIGWINCH); time.sleep(.3); key("Return"); time.sleep(.6); s = saved(); ok(len(s) == 3 and s[1].startswith(SITE + "/two\ta b c d e f xxx") and s[1].count("\t") == 1 and 300 <= len(s[1].split("\t")[1]) <= 310, f"tabs, line ends and 400 letters: one line, {s[1].split(chr(9))[1][:14]!r}…")
    click(b(s[1].split("\t")[1])[0], 3); click(widgets("GtkMenuItem", "Rename…")[0]); rename(""); ok(saved()[1] == f"{SITE}/two\t{SITE}/two", "no name at all: its address"); click(b(SITE + "/two")[0], 3); click(widgets("GtkMenuItem", "Rename…")[0]); rename("Zwei & <b>drei</b>"); ok(saved()[1].endswith("\tZwei & <b>drei</b>"), "signs that mean something elsewhere")
    n = len(tabs()); click(b("Three")[0], 3); click(widgets("GtkMenuItem", "Open in new tab")[0]); time.sleep(1.5); ok(len(tabs()) == n + 1, "Open in new tab"); click(b("Three")[0], 3); click(widgets("GtkMenuItem", "Remove")[0]); ok(len(saved()) == 2 and not b("Three"), "Remove: gone from the disk and from both windows"); end()
    print("-- from the menus", flush=True); many = [(f"{SITE}/{i}", f"Place number {i}") for i in range(30)]; start(SITE + "/front", ini=BAR, marks=many); main_menu(); click(widgets("GtkMenuItem", "Place number 3")[0], 3); time.sleep(.4); ok(items() == ["Open in new tab", "Rename…", "Remove"], f"a right click in the menu: {items()}"); click(widgets("GtkMenuItem", "Rename…")[0]); rename("Third"); ok(saved()[3].endswith("\tThird") and bool(b("Third")), "renamed")
    t = tabs()[0]["uri"]; click(widgets("GtkButton", "»")[0]); time.sleep(.4); l = items()[0]; click(widgets("GtkMenuItem", l)[0], 3); time.sleep(.4); click(widgets("GtkMenuItem", "Remove")[0]); ok(len(saved()) == 29 and not any(s.endswith("\t" + l) for s in saved()) and tabs()[0]["uri"] == t, f"\"{l}\" behind \"»\": removed, and not opened")
    print("-- from the window with all of them", flush=True); main_menu(); click(widgets("GtkMenuItem", "All 29 bookmarks…")[0]); until(lambda: widgets("GtkTreeView")); time.sleep(.6); v = widgets("GtkTreeView")[0]; row = lambda i: dict(v, y=v["y"] + 24 + 23 * i, h=20); click(row(1)); key("F2"); was = rename("First"); ok(was == "Place number 1" and saved()[1].endswith("\tFirst"), "F2")
    click(widgets("GtkButton", "Rename…")[0]); was = rename("The first"); ok(was == "First" and saved()[1].endswith("\tThe first"), "the button, and the same one is still chosen"); click(row(4), 3); click(widgets("GtkMenuItem", "Rename…")[0]); was = rename("Fourth"); ok(was == "Place number 4" and saved()[4].endswith("\tFourth"), "a right click chooses that row"); time.sleep(.6); click(row(4), 3); m = items(); click(widgets("GtkMenuItem", "Remove")[0]); s = saved(); ok(len(s) == 28 and not any(l.endswith("Fourth") for l in s), f"Remove there, on the row that's still where it was: {len(s)} left")
    v = widgets("GtkTreeView")[0]; x("mousemove", v["x"] + 60, v["y"] + 200); x("click", "--repeat", 12, "--delay", 40, 5); time.sleep(.6); near = lambda: subprocess.run(["import", "-window", "root", "-crop", f"{v['w'] - 30}x{200}+{v['x']}+{v['y'] + 30}", "+repage", "rgb:-"], capture_output=True).stdout; click(row(5)); click(widgets("GtkButton", "Rename…")[0]); until(lambda: x("search", "--onlyvisible", "--name", "^Rename Bookmark$")); was = field()["text"]; key("Escape"); time.sleep(.5); one = near(); click(widgets("GtkButton", "Rename…")[0]); rename(was + "."); two = near()
    ok(len(one) == len(two) and 0 < sum(p != q for p, q in zip(one, two)) < 300, f"further down in the list, \"{was}\" gets a full stop: that, and nothing else in the list has moved"); front("^Bookmarks$"); key("Escape")
    print("-- a folder that can't be written", flush=True); s = saved(); os.chmod(DATA, 0o500); click(b("Third")[0], 3); click(widgets("GtkMenuItem", "Rename…")[0]); rename("Lost"); said = [w["text"] for w in widgets("GtkLabel") if "couldn’t" in w["text"]]; key("Return"); time.sleep(.4); ok(bool(said) and saved() == s and bool(b("Third")) and not b("Lost"), f"the name is as it was, and it says so: {said}")
    click(b("Third")[0], 3); click(widgets("GtkMenuItem", "Remove")[0]); time.sleep(.4); said = [w["text"] for w in widgets("GtkLabel") if "couldn’t" in w["text"]]; key("Return"); time.sleep(.4); os.chmod(DATA, 0o700); ok(bool(said) and bool(b("Third")) and on_bar(3) == "Third", f"nor is it removed, and it's where it was: {said}"); end()


def on_bar(i): return [w["text"] for w in widgets("GtkButton") if w["text"] and w["text"] != "»"][i]


def together():     # several at once in the window with all of them, and one step back
    many = [(SITE + "/front", "Front")] + [(f"{SITE}/{i}", f"Place number {i}") for i in range(1, 21)]; red = {f"{SITE}/{i}": png("#c00000", 32) for i in (2, 4, 15)}; row = lambda i: dict(v, y=v["y"] + 24 + 23 * i, h=20); can = lambda t: [w["can"] for w in widgets("GtkButton", t)] == [1]; asks = lambda: [w["text"] for w in widgets("GtkLabel") if w["text"].startswith("Remove all")]; field = lambda: widgets("GtkSearchEntry")[0]
    left = lambda: [int(l.split("/")[-1].split("\t")[0].replace("front", "0")) for l in saved()]; whole = list(range(21)); but = lambda *n: [i for i in whole if i not in n]
    def held(k, *rows): x("keydown", k); [click(row(i)) for i in rows]; x("keyup", k); time.sleep(.3)
    def opened(n=21): main_menu(); click(widgets("GtkMenuItem", f"All {n} bookmarks…")[0]); until(lambda: widgets("GtkTreeView")); time.sleep(.6); return widgets("GtkTreeView")[0]
    print("-- several at once", flush=True); start(SITE + "/front", ini=BAR); give("21.html", with_icons(many, red)); key("Return"); s = saved(); time.sleep(6); p = points(); ok(len(s) == 21 and len(p) == 3, f"{len(s)} bookmarks, {len(p)} of them with an icon"); v = opened(); ok(not can("Undo") and not can("Remove"), "nothing to undo yet, and nothing chosen")
    click(row(2)); held("shift", 5); ok(can("Remove") and not can("Rename…") and not can("Open"), "a click and another with Shift: four are chosen, and only Remove is for several"); click(widgets("GtkButton", "Remove")[0]); ok(left() == but(2, 3, 4, 5) and not asks(), f"gone, without a question: {len(left())} left"); ok(widgets("GtkTreeView")[0]["focus"] == 1, "and the list still has the focus"); ok(on_bar(2) == "Place number 6", "from the bar too")
    ok(can("Undo") and can("Rename…"), "there's a step back, and the next one is chosen"); time.sleep(6); ok(len(points()) == 1, "their icons are gone from the disk"); click(widgets("GtkButton", "Undo")[0]); ok(saved() == s and not can("Undo") and on_bar(2) == "Place number 2", "Undo: every one in its old place, on the disk and on the bar"); time.sleep(6); ok(points() == p, "with their icons"); key("super+z"); ok(saved() == s, "one step, no more")
    click(row(1)); held("super", 3, 8); click(row(3), 3); m = {w["text"]: w["can"] for w in widgets("GtkMenuItem")}; ok(m == {"Open in new tab": 0, "Rename…": 0, "Remove": 1}, f"Command adds one at a time; a right click on one of them is for all: {m}"); click(widgets("GtkMenuItem", "Remove")[0]); ok(left() == but(1, 3, 8), f"{len(left())} left"); key("super+z"); ok(saved() == s, "Command-Z")
    click(row(0)); held("ctrl", 2); held("ctrl", 2); key("Delete"); ok(left() == but(0), "one taken out of the choice again; the Delete key"); front("Front|localhost|127|Browser"); key("ctrl+d"); front("^Bookmarks$"); t = saved(); key("ctrl+z"); ok(sorted(saved()) == sorted(t) and len(t) == 21 and len(set(l.split("\t")[0] for l in saved())) == 21, "bookmarked again in the meantime: it's not there twice"); end()
    print("-- all of them", flush=True); start(SITE + "/front", ini=BAR); give("21.html", with_icons(many, red)); key("Return"); s = saved(); v = opened(); key("super+a"); key("Delete"); ok(asks() == ["Remove all 21 bookmarks?"] and saved() == s, f"Command-A as soon as it's open, and Delete: {asks()}"); key("Escape"); ok(saved() == s and bool(widgets("GtkTreeView")) and not can("Undo"), "Escape: nothing has gone")
    click(widgets("GtkButton", "Remove")[0]); click([w for w in widgets("GtkButton", "Remove") if w["active"]][0]); ok(saved() == [] and not widgets("GtkButton", "Place number 1"), "Remove: none on the disk, none on the bar"); ok(can("Undo") and not can("Remove"), "the window is still there"); key("super+z"); ok(saved() == s and on_bar(1) == "Place number 1", "Command-Z: all are back")
    click(widgets("GtkSearchEntry")[0]); x("type", "--delay", 40, "number 1"); time.sleep(.8); key("ctrl+a"); key("Delete"); ok(saved() == s and not asks() and field()["text"] == "", "select all in the words one looks for is for the words"); x("type", "--delay", 40, "number 1"); time.sleep(.8); click(row(0)); key("super+a"); key("Delete"); ok(left() == but(1, *range(10, 20)) and not asks(), f"those that were found, all together, without a question: {left()}"); key("super+z"); ok(saved() == s, "and back"); click(widgets("GtkSearchEntry")[0]); key("ctrl+a"); key("Delete"); time.sleep(.8); click(row(3), 4); click(row(3), 4)      # (up to the first row again)
    front("Front|localhost|127|Browser"); click(widgets("GtkButton", "Place number 2")[0], 3); click(widgets("GtkMenuItem", "Remove")[0]); front("^Bookmarks$"); ok(left() == but(2) and can("Undo"), "one removed from the bar meanwhile"); os.chmod(DATA, 0o500); key("super+z"); said = [w["text"] for w in widgets("GtkLabel") if "couldn’t" in w["text"]]; key("Return"); ok(bool(said) and left() == but(2) and can("Undo"), f"it can't be written: {said}, and there's still a step back"); os.chmod(DATA, 0o700)
    key("super+z"); ok(saved() == s, "and now it can"); click(row(2)); held("shift", 4); os.chmod(DATA, 0o500); click(widgets("GtkButton", "Remove")[0]); said = [w["text"] for w in widgets("GtkLabel") if "couldn’t" in w["text"]]; key("Return"); os.chmod(DATA, 0o700); ok(bool(said) and saved() == s and on_bar(2) == "Place number 2" and not can("Undo"), "several that can't be removed are all still there")
    click(row(2)); key("Delete"); time.sleep(.3); t = left(); key("Escape"); time.sleep(.5); ok(not widgets("GtkTreeView") and t == but(2), f"one more removed, and the window closed: {t}, {len(widgets('GtkTreeView'))}"); v = opened(20); ok(not can("Undo"), "and with it the step back is gone"); end()
    print("-- in the menu from the first one on", flush=True); after = lambda: (lambda m: m[m.index("Bookmark this page") + 1:m.index("Import bookmarks…")])([w["text"] for w in widgets("GtkMenuItem")])
    for n, last in ((0, []), (1, ["All bookmarks…"]), (5, ["All bookmarks…"]), (8, ["All bookmarks…"]), (9, ["All 9 bookmarks…"])):
        start(SITE + "/front", marks=many[1:n + 1]); main_menu(); m = after(); w = [w for k in ("GtkMenuItem", "GtkCheckMenuItem") for w in widgets(k)]; high = max(i["y"] + i["h"] for i in w) - min(i["y"] for i in w)
        ok(m == [t for _, t in many[1:n + 1]][:8] + last and min(i["y"] for i in w) >= 0 and max(i["y"] + i["h"] for i in w) <= 768, f"{n}: {m[-1:]}, the menu's items are {high} lines high")
        if n == 5: click(widgets("GtkMenuItem", last[0])[0]); until(lambda: widgets("GtkTreeView")); time.sleep(.6); v = widgets("GtkTreeView")[0]; s = saved(); click(row(1)); key("Delete"); a = left(); key("super+z"); ok(a == [1, 3, 4, 5] and saved() == s, f"the window with five: one removed, {a}, and brought back")
        end()
    print("-- four hundred", flush=True); start(SITE + "/front", ini=BAR, marks=[(f"{SITE}/{i}", f"Place number {i}") for i in range(400)]); s = saved(); v = opened(400); click(row(4)); held("shift", 9); key("super+a"); click(widgets("GtkButton", "Remove")[0]); ok(asks() == ["Remove all 400 bookmarks?"], f"{asks()}"); click([w for w in widgets("GtkButton", "Remove") if w["active"]][0]); ok(saved() == [], "all of them")
    key("super+z"); ok(saved() == s and on_bar(0) == "Place number 0", "all back, in their order"); click(widgets("GtkSearchEntry")[0]); x("type", "--delay", 40, "number 1"); time.sleep(.8); click(row(0)); key("super+a"); key("Delete"); ok(len(saved()) == 400 - 111 and not asks(), f"the 111 with \"number 1\" in them: {len(saved())} left"); key("super+z"); ok(saved() == s, "and back between the others"); click(row(1)); key("Delete"); ok(left() == [i for i in range(400) if i != 10], "the list shows what there is: its second row is number 10"); end()


PARTS = [opens_with, bookmarks, importing, bar, bar_room, menu_room, icons, renaming, together]


NAMES = ["Stuff", "MetService: Wellington weather", "Trade Me", "The Guardian", "Low End Mac", "A forum for PowerPC Macs", "Gentoo Wiki", "National Library of New Zealand", "Radio New Zealand", "Papers Past", "Te Papa", "Macintosh Garden", "Kernel.org", "Thingiverse"]


LOOKS = {0: ("#3a6ea5", "circle", "S"), 1: ("#0b7a75", "square", "M"), 2: ("#c8102e", "circle", "T"), 3: ("#052962", "circle", "G"), 5: ("#6b4fa0", "square", "P"), 6: ("#54487a", "circle", ""), 8: ("#d6001c", "square", "R"), 9: ("#7a5c2e", "square", "P"), 12: ("#e0a800", "circle", "K")}


def icon_pictures():     # bookmarks with icons, and some without
    marks = [(f"https://place.example/{i}", t) for i, t in enumerate(NAMES)] + [(f"https://more.example/{i}", f"Another page {i}") for i in range(20)]; icons = {f"https://place.example/{i}": png(c, 32, s, w) for i, (c, s, w) in LOOKS.items()}
    for dark in (False, True):
        look(dark); d = "dark" if dark else "light"
        start(ini="[bookmarks]\nbar=true\n"); print(give("b.html", with_icons(marks, icons))); key("Return"); key("ctrl+t"); time.sleep(1); picture(f"icons-bar-{d}"); click(widgets("GtkButton", "»")[0]); picture(f"icons-more-{d}"); key("Escape")
        main_menu(); picture(f"icons-menu-{d}"); click(widgets("GtkMenuItem", f"All {len(marks)} bookmarks…")[0]); time.sleep(1); picture(f"icons-all-{d}"); key("Escape"); time.sleep(.5)
        w = widgets("GtkButton", NAMES[1])[0]; click(w, 3); picture(f"icons-right-{d}"); click(widgets("GtkMenuItem", "Rename…")[0]); time.sleep(.6); picture(f"icons-rename-{d}"); key("Escape"); end()


def pictures():
    if sys.argv[3:4] == ["icons"]: return icon_pictures()
    for dark in (False, True):
        look(dark); d = "dark" if dark else "light"
        start(SITE + "/front", ini=f"[start]\nopens-with=home\nhome={SITE.replace('127.0.0.1', 'localhost')}/\n"); key("ctrl+comma"); time.sleep(2); picture(f"settings-{d}"); end()
        for n in (0, 5, 14): start(marks=[(f"https://place.example/{i}", t) for i, t in enumerate(NAMES[:n])]); picture(f"start-page-{n}-{d}"); end()
        start(marks=[(f"https://place.example/{i}", f"{NAMES[i % 14]} {i // 14 or ''}") for i in range(400)]); main_menu(); picture(f"menu-{d}"); click(widgets("GtkMenuItem", "All 400 bookmarks…")[0]); time.sleep(1); picture(f"all-bookmarks-{d}"); end()
        start(marks=[(f"https://place.example/{i}", t) for i, t in enumerate(NAMES)], ini="[bookmarks]\nbar=true\n"); picture(f"bar-{d}"); click(widgets("GtkButton", "»")[0]); picture(f"bar-more-{d}"); end()
        start(ini="[start]\nnew-tabs=blank\n"); key("ctrl+t"); time.sleep(1); picture(f"blank-tab-{d}"); end()
        for low in (53, 300): dock = edges(22, low, 0); start(marks=[(f"https://place.example/{i}", t) for i, t in enumerate(NAMES)]); main_menu(); picture(f"menu-{low}-below-{d}"); end(); dock.terminate(); dock.wait()


try:
    for d in (H + "/.cache", CONF, DATA, T + "/share/themes"): os.makedirs(d)
    shutil.copytree(ROOT + "/branding/desktop/theme", T + "/share/themes/G4"); open(T + "/spy.c", "w").write(SPY); shutil.copy(ROOT + "/browser/start.html", T + "/start.html")
    flags = shlex.split(subprocess.run("pkg-config --cflags --libs webkit2gtk-4.1 libxml-2.0", shell=True, capture_output=True, text=True).stdout)
    for name, more in (("g4-browser", []),) if PICTURES else (("g4-browser", []), ("not-isolated", ["-DNOT_ISOLATED"])): subprocess.run(["cc", "-O1", "-std=gnu11", "-w", f'-DANSWER="{ANSWER}"', f'-DFILTERS="{T}/none"', f'-DSTART_FILE="{T}/start.html"', *more, "-I", ROOT + "/browser", "-o", f"{T}/{name}", T + "/spy.c", ROOT + "/browser/reader.c", *flags, "-lm"], check=True)
    shutil.copytree(ROOT + "/apps/wm", T + "/wm"); subprocess.run("make -s clean; make -s -j2 CFLAGS=-O1", shell=True, cwd=T + "/wm", check=True, capture_output=True)
    open(T + "/fonts.conf", "w").write(f'<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd"><fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>{SHARE}/fonts/inter</dir><cachedir>{T}/fccache</cachedir></fontconfig>')
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}; env.update(HOME=H, XDG_DATA_DIRS=f"{T}/share:{SHARE}:/usr/local/share:/usr/share", FONTCONFIG_FILE=T + "/fonts.conf", WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", NO_AT_BRIDGE="1", GSETTINGS_BACKEND="memory", LC_ALL="C.UTF-8")
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start(); SITE = f"http://127.0.0.1:{server.server_port}"
    look(False); wm = subprocess.Popen([T + "/wm/g4-wm"], env=env, stdout=open(T + "/wm.log", "w"), stderr=subprocess.STDOUT); time.sleep(2)
    if PICTURES: os.makedirs(PICTURES, exist_ok=True); pictures(); raise SystemExit
    for part in PARTS:
        if not sys.argv[1:] or part.__name__ in sys.argv[1:]: part()
finally:
    for p in (browser, wm):
        if p and p.poll() is None: p.kill()
    if (bad or sys.exc_info()[0] not in (None, SystemExit)) and os.path.exists(T + "/log"): print(open(T + "/log", errors="replace").read()[-1500:])
    shutil.rmtree(T, ignore_errors=True)
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
