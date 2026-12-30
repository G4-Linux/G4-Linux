#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What the Browser opens with (browser/startpage.h): its start page or a page of the person's own, chosen in the settings window or written into settings.ini, good addresses and broken ones.
The bookmarks on the start page: which, how they're written, and that no website gets at them, whatever way it tries; how long a new tab takes with them; tabs that are blank.
"Import bookmarks…" with files good and bad (how they're read is browser-import.sh's), the menu when there are hundreds, and the window that has all of them.
The bookmarks bar: what fits, what's behind "»", and that there's nothing of it while it's off.
The real Browser with our window manager and theme on a virtual screen; a few lines around it say what its windows and tabs show.

  browser-start-page.py                     the checks, some two minutes; on Linux with WebKitGTK, Xvfb, xdotool, a compiler, and the build root's fonts and icons if it's there
  browser-start-page.py PART                one part of them: opens_with, bookmarks, importing, bar
  browser-start-page.py --pictures FOLDER   pictures of what it's about, light and dark
"""
import http.server, json, os, re, shlex, shutil, signal, subprocess, sys, tempfile, threading, time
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
	fprintf(f, ",\n{\"kind\": \"%s\", \"text\": \"%s\", \"x\": %d, \"y\": %d, \"w\": %d, \"h\": %d, \"can\": %d, \"focus\": %d, \"on\": %d}", G_OBJECT_TYPE_NAME(w), said(t), x + (gtk_widget_get_has_window(w) ? 0 : a.x), y + (gtk_widget_get_has_window(w) ? 0 : a.y), a.width, a.height,
	        gtk_widget_is_sensitive(w), gtk_widget_has_focus(w), GTK_IS_TOGGLE_BUTTON(w) ? gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)) : GTK_IS_CHECK_MENU_ITEM(w) ? gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(w)) : 0);
	if (GTK_IS_CONTAINER(w) && !WEBKIT_IS_WEB_VIEW(w)) gtk_container_forall(GTK_CONTAINER(w), tell, f);
}
static gboolean asked(gpointer u)
{
	FILE *f = fopen(ANSWER ".new", "w"); fprintf(f, "{\"served\": %d, \"tabs\": [", served);
	for (GList *l = g_list_last(views); l; l = l->prev) fprintf(f, "%s{\"uri\": \"%s\", \"title\": \"%s\", \"tab\": \"%s\", \"front\": %d}", l->next ? ", " : "", said(webkit_web_view_get_uri(l->data)), said(webkit_web_view_get_title(l->data)),
		said(gtk_label_get_text(g_object_get_data(l->data, "label"))), in_front(l->data));
	fprintf(f, "], \"widgets\": [{\"kind\": \"\", \"text\": \"\"}");
	for (GList *l = gtk_window_list_toplevels(); l; l = l->next) if (GTK_IS_BIN(l->data) && gtk_widget_get_mapped(l->data) && gtk_bin_get_child(l->data)) tell(gtk_bin_get_child(l->data), f);
	fprintf(f, "]}\n"); fclose(f); g_rename(ANSWER ".new", ANSWER); return TRUE;
}
int main(int argc, char **argv) { g_unix_signal_add(SIGUSR2, asked, NULL); g_unix_signal_add(SIGHUP, page, NULL); return browser_main(argc, argv); }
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
        Site.asked.append(s.path); name = s.path.strip("/").split("?")[0]; body = Site.pages.get(name, f"<!DOCTYPE html><title>{name or 'home'}</title><p>{name}").encode()
        s.send_response(200); s.send_header("Content-Type", "text/html; charset=utf-8"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)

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
    x("mousemove", int(v["x"] + px), int(v["y"] + py)); time.sleep(.3); x("click", 1); time.sleep(1.2); settled(); ok(tabs()[0]["title"] == "two", "its link opens the page"); key("alt+Left"); ok(until(lambda: tabs()[0]["title"] == "Start Page", 8) and "marks" in page() and address()["text"] == "", "Back: the start page, with the bookmarks"); key("ctrl+r"); time.sleep(1); settled(); ok("marks" in page(), "loaded again: the same"); end()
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


PARTS = [opens_with, bookmarks, importing, bar]


NAMES = ["Stuff", "MetService: Wellington weather", "Trade Me", "The Guardian", "Low End Mac", "A forum for PowerPC Macs", "Gentoo Wiki", "National Library of New Zealand", "Radio New Zealand", "Papers Past", "Te Papa", "Macintosh Garden", "Kernel.org", "Thingiverse"]


def pictures():
    for dark in (False, True):
        look(dark); d = "dark" if dark else "light"
        start(SITE + "/front", ini=f"[start]\nopens-with=home\nhome={SITE.replace('127.0.0.1', 'localhost')}/\n"); key("ctrl+comma"); time.sleep(2); picture(f"settings-{d}"); end()
        for n in (0, 5, 14): start(marks=[(f"https://place.example/{i}", t) for i, t in enumerate(NAMES[:n])]); picture(f"start-page-{n}-{d}"); end()
        start(marks=[(f"https://place.example/{i}", f"{NAMES[i % 14]} {i // 14 or ''}") for i in range(400)]); main_menu(); picture(f"menu-{d}"); click(widgets("GtkMenuItem", "All 400 bookmarks…")[0]); time.sleep(1); picture(f"all-bookmarks-{d}"); end()
        start(marks=[(f"https://place.example/{i}", t) for i, t in enumerate(NAMES)], ini="[bookmarks]\nbar=true\n"); picture(f"bar-{d}"); click(widgets("GtkButton", "»")[0]); picture(f"bar-more-{d}"); end()
        start(ini="[start]\nnew-tabs=blank\n"); key("ctrl+t"); time.sleep(1); picture(f"blank-tab-{d}"); end()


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
