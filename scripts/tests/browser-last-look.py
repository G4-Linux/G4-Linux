#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A page as it was, while it loads (browser/lastlook.h): when a picture of it is kept and when never, that it's shown at once, what works in it, and when the page takes over. The real Browser with our window manager and theme on a virtual
screen, with real clicks and keys, on pages of this test's own whose server answers as late as it's told to. Some four minutes.

  browser-last-look.py                     the checks; on Linux with WebKitGTK, Xvfb, xdotool, ImageMagick, a compiler, and the build root's fonts and icons if it's there
  browser-last-look.py --pictures FOLDER   the page, its picture with each line, and the setting, light and dark
"""
import http.server, json, os, re, shlex, shutil, signal, stat, subprocess, sys, tempfile, threading, time
sys.dont_write_bytecode = True
PICTURES = os.path.abspath(sys.argv[2]) if sys.argv[1:2] == ["--pictures"] else ""
if "LAST_LOOK" not in os.environ:
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, LAST_LOOK="1")).returncode)
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); T = tempfile.mkdtemp(prefix="last-look-", dir=os.environ.get("TMPDIR", "/var/tmp")); bad = looked = 0; browser = wm = None
H = T + "/home"; ANSWER = T + "/answer"; SHARE = os.path.expanduser("~/work/buildroot-ppc/usr/share"); LOOKS = H + "/.cache/g4-browser/looks"

SPY = r"""#define main browser_main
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
static int painted;      /* so often was most of a picture painted */
static gboolean paints(GSignalInvocationHint *h, guint n, const GValue *p, gpointer u)
{
	GtkWidget *w = g_value_get_object(p); GdkRectangle a; Shown *s = WEBKIT_IS_WEB_VIEW(w) ? shown_on(WEBKIT_WEB_VIEW(w)) : NULL;
	if (s && !s->peeks && gdk_cairo_get_clip_rectangle(g_value_get_boxed(p + 1), &a) && a.width * a.height > 100000) painted++;
	return TRUE;
}
static gboolean asked(gpointer u)
{
	Browser *b = views ? g_object_get_data(views->data, "browser") : NULL;
	static gulong hook; if (!hook) hook = g_signal_add_emission_hook(g_signal_lookup("draw", GTK_TYPE_WIDGET), 0, paints, NULL, NULL);
	WebKitWebView *v = b ? current_view(b) : NULL; Shown *s = v ? shown_on(v) : NULL; g_autofree char *when = s ? look_when(s->look->head.at) : NULL;
	FILE *f = fopen(ANSWER ".new", "w"); fprintf(f, "{\"look\": \"%s\", \"when\": \"%s\", \"keeping\": %d, \"painted\": %d, \"tabs\": [", s ? LOOK_WORDS[s->state] : "", when ? when : "", v && g_object_get_data(G_OBJECT(v), "keeping"), painted);
	for (GList *l = g_list_last(views); l; l = l->prev) fprintf(f, "%s{\"title\": \"%s\", \"uri\": \"%s\", \"front\": %d}", l->next ? ", " : "", webkit_web_view_get_title(l->data) ?: "", webkit_web_view_get_uri(l->data) ?: "", in_front(l->data));
	fprintf(f, "], \"widgets\": [{\"kind\": \"\", \"text\": \"\"}");
	for (GList *l = gtk_window_list_toplevels(); l; l = l->next) if (GTK_IS_BIN(l->data) && gtk_widget_get_mapped(l->data) && gtk_bin_get_child(l->data)) tell(gtk_bin_get_child(l->data), f);
	fprintf(f, "]}\n"); fclose(f); g_rename(ANSWER ".new", ANSWER); return TRUE;
}
/* What a test asks for with SIGHUP: a word in a file. */
static void button(WebKitWebView *v, GdkEventType t) { GdkEvent *e = gdk_event_new(t); e->button.window = g_object_ref(gtk_widget_get_window(GTK_WIDGET(v))); e->button.send_event = TRUE; e->button.x = 470; e->button.y = 125; e->button.button = 1; e->button.time = GDK_CURRENT_TIME;
	gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default()))); gtk_main_do_event(e); gdk_event_free(e); }
static gboolean press(gpointer v) { button(v, GDK_BUTTON_PRESS); button(v, GDK_BUTTON_RELEASE); return FALSE; }
static gboolean over(gpointer v) { if (shown_on(v)) return TRUE; press(v); g_timeout_add(150, press, v); g_timeout_add(500, press, v); return FALSE; }
static gboolean told(gpointer u)
{
	g_autofree char *what = NULL; g_file_get_contents(ANSWER ".do", &what, NULL, NULL); Browser *b = g_object_get_data(views->data, "browser"); WebKitWebView *v = current_view(b);
	if (!strcmp(what, "press when it's over")) g_timeout_add(5, over, v);
	if (!strcmp(what, "the others sleep")) for (GList *l = views; l; l = l->next) if (l->data != v) tab_sleeps(l->data);
	if (!strcmp(what, "private")) {
		WebKitWebView *p = WEBKIT_WEB_VIEW(g_object_ref_sink(webkit_web_view_new_with_context(webkit_web_context_new_ephemeral()))); const char *uri = webkit_web_view_get_uri(v); gboolean never = FALSE; look_keep_soon(v); look_keep_soon(p);
		g_message("private: %d %d %d", webkit_web_view_is_ephemeral(p), look_allowed(v, uri, &never), look_allowed(p, uri, &never)); g_object_unref(p);
	}
	return TRUE;
}
int main(int argc, char **argv) { g_unix_signal_add(SIGUSR2, asked, NULL); g_unix_signal_add(SIGHUP, told, NULL); return browser_main(argc, argv); }
"""
WORDS = "the kauri of the ranges are dying of a disease in the soil and walkers carry it from track to track say the rangers who look after them".split()
def text(n, seed): return " ".join(WORDS[(i * 7 + seed * 5 + i // 9) % len(WORDS)] for i in range(n))
def news(title, seed=1, extra="", rows=9):
    return f"""<!DOCTYPE html><html><head><meta charset=utf-8><title>{title}</title><style>body {{ margin: 0; font: 15px 'DejaVu Sans' }} header {{ background: #246; color: #fff; font-size: 30px; padding: 24px 30px 18px }} .r {{ display: flex; height: 260px; gap: 24px; padding: 0 30px }} .r div {{ flex: 1; overflow: hidden }}
a.top {{ position: absolute; left: 30px; top: 100px; width: 280px; height: 50px; background: #fd8 }} button {{ position: absolute; left: 330px; top: 100px; width: 280px; height: 50px }} input {{ position: absolute; left: 630px; top: 100px; width: 280px; height: 44px; box-sizing: border-box }} main {{ padding-top: 80px }}</style></head><body>
<header>{title}</header><a class=top href="/other">Another page</a><button onclick="document.title = 'pressed ' + (window.n = (window.n || 0) + 1)">A button</button><input oninput="document.title = 'typed ' + this.value">{extra}<main>""" + "".join(f"<div class=r>" + "".join(f"<div><h3>{text(5, seed + r + c)}</h3><p>{text(50, seed + r * 3 + c)}</div>" for c in range(3)) + "</div>" for r in range(rows)) + "</main></body></html>"
def late_words(title): whole = news(title); at = whole.index("<main>"); return whole[:whole.index("<header>")] + "<div id=all></div><script>setTimeout(() => { all.innerHTML = " + json.dumps(whole[whole.index("<header>"):whole.index("</body>")]).replace("</", "<\\/") + "; }, 3500)</script></body></html>"
def other_layout(title): return f"<!DOCTYPE html><title>{title}</title><body style='margin: 0; background: #123; color: #eee; font: 40px/60px sans-serif; text-align: center'>" + "<br>".join(text(6, i) for i in range(30))
PAGES = {"/news": lambda: news("The news"), "/other": lambda: news("Another page", 5), "/third": lambda: news("A third page", 9), "/secret": lambda: news("Not to be stored", 3), "/password": lambda: news("Log in", 3, "<input type=password style='top: 160px'>"), "/card": lambda: news("Pay", 3, "<input autocomplete=cc-number style='top: 160px'>"),
         "/frame": lambda: news("Log in, in a frame", 3, "<iframe src='/password' style='position: absolute; top: 600px'></iframe>"), "/form": lambda: news("A form", 3, "<form method=post action='/answer' style='position: absolute; left: 30px; top: 160px; margin: 0'><button style='position: static'>Send</button></form>"), "/answer": lambda: news("The answer", 3),
         "/place": lambda: news("A long page", 4, "<script>addEventListener('scroll', () => document.title = 'at ' + Math.round(scrollY))</script>", 20), "/asks": lambda: news("Asks", 4, ASKS), "/moved": lambda: news("Where it moved to", 6), "/works": lambda: news("At work", 6, WORKS), "/menu": lambda: news("With a menu", 6, "<nav style='opacity: 0; position: absolute; left: 330px; top: 100px'>" + "<a href='/third' style='position: absolute; width: 280px; height: 50px'>Not open</a>" * 300 + "</nav>"), "/form2": lambda: news("Another form", 3, "<form method=post action='/sends' style='position: absolute; left: 30px; top: 160px; margin: 0'><button style='position: static'>Send</button></form>")}
WORKS = "<script>{ const end = performance.now() + 9000, i = setInterval(() => { const t = performance.now(); while (performance.now() - t < 40); if (t > end) clearInterval(i) }, 60) }</script>"      # nine seconds at two thirds of a processor
def builds(title): whole = late_words(title); return whole.replace("3500", "6500").replace("<div id=all>", WORKS.replace("9000", "6000") + "<div id=some style='position: fixed; inset: 0'></div><script>{ let n = 0; const i = setInterval(() => { some.style.background = n++ % 2 ? '#fff' : '#fefefe'; if (n > 90) { clearInterval(i); some.remove() } }, 60) }</script><div id=all>")
ASKS = ""; LATE = {}; HOW = {}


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
    def do_POST(s): s.rfile.read(int(s.headers.get("Content-Length") or 0)); s.do_GET()
    def do_GET(s):
        asked.append(s.path); time.sleep(LATE.get(s.path, 0)); how = HOW.get(s.path)
        if how == "gone": s.connection.close(); return
        if how == "moved": s.send_response(302); s.send_header("Location", "/moved"); s.send_header("Content-Length", "0"); s.end_headers(); return
        if s.path in ("/short", "/sends"): s.send_response(302); s.send_header("Location", "/moved"); s.send_header("Content-Length", "0"); s.end_headers(); return
        page = how if callable(how) else PAGES.get(s.path); body = (page() if page else "<title>not there</title>not there").encode(); s.send_response(503 if how == "broken" else 200 if page else 404); s.send_header("Content-Type", "text/html; charset=utf-8"); s.send_header("Cache-Control", "no-store" if s.path == "/secret" or how == "no-store" else "no-cache"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)
    def log_message(s, *a): pass


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()
def key(*k): x("key", "--delay", 60, *k); time.sleep(.35)


def now():
    if os.path.exists(ANSWER): os.unlink(ANSWER)
    os.kill(browser.pid, signal.SIGUSR2); until(lambda: os.path.exists(ANSWER)); return json.load(open(ANSWER))


def widgets(kind, text=None): return [w for w in now()["widgets"] if kind == w["kind"] and text in (None, w["text"])]
def click(w, dy=None, button=1): x("mousemove", w["x"] + w["w"] // 2, w["y"] + (w["h"] // 2 if dy is None else dy)); time.sleep(.2); x("click", button); time.sleep(.3)
def titles(): return [t["title"] for t in now()["tabs"]]
def title(): return next(t["title"] for t in now()["tabs"] if t["front"])
def view(): return widgets("WebKitWebView")[0]
def at(dx, dy, *more): w = view(); x("mousemove", w["x"] + dx, w["y"] + dy, *(more or ("click", 1))); time.sleep(.25)
def shows(what, seconds=15): return until(lambda: title() == what and not now()["look"], seconds)
def kept(): return sorted(os.listdir(LOOKS)) if os.path.isdir(LOOKS) else []
def was_kept(seconds=9, more=1): n = len(kept()); return until(lambda: len(kept()) >= n + more, seconds)
def address(uri): key("ctrl+l"); key("ctrl+a"); x("type", "--delay", 20, uri); key("Return")
def do(what): open(ANSWER + ".do", "w").write(what); os.kill(browser.pid, signal.SIGHUP)
def screen(): return subprocess.run(["import", "-window", "root", "-depth", "8", "rgb:-"], capture_output=True).stdout
def below_line(a, b):      # how many of the points below the line differ (not the scroll bar: that comes and goes)
    w = view(); at = [(x, y) for y in range(w["y"] + 28, w["y"] + w["h"] - 6) for x in range(w["x"], w["x"] + w["w"] - 12) if a[(y * 1024 + x) * 3:(y * 1024 + x) * 3 + 3] != b[(y * 1024 + x) * 3:(y * 1024 + x) * 3 + 3]]
    if at: [open(f"{os.environ.get('KEEP', T)}/{n}.rgb", "wb").write(p) for n, p in (("before", a), ("after", b))]; print("        between", [f(p[i] for p in at) - w["xy"[i]] for f in (min, max) for i in (0, 1)])
    return len(at)


def start(*uris, on=True, keep=False):
    global browser
    if not keep: [shutil.rmtree(H + d, ignore_errors=True) for d in ("/.config/g4-browser", "/.local", "/.cache")]
    if on: os.makedirs(H + "/.config/g4-browser", exist_ok=True); open(H + "/.config/g4-browser/settings.ini", "w").write("[pages]\nlooks=true\n")
    LATE.clear(); HOW.clear(); asked.clear(); browser = subprocess.Popen([T + "/g4-browser", *uris], env=env, stdout=open(T + "/log", "a"), stderr=subprocess.STDOUT)
    until(lambda: x("search", "--onlyvisible", "--class", "g4-browser"), 60); until(lambda: all(titles()[:1]), 30); time.sleep(.5)


def end(): browser.terminate(); browser.wait(20)
class Quiet(http.server.ThreadingHTTPServer): daemon_threads = True; handle_error = lambda *a: None


def look(dark):
    os.makedirs(H + "/.config/gtk-3.0", exist_ok=True)
    open(H + "/.config/gtk-3.0/settings.ini", "w").write(f"[Settings]\ngtk-theme-name = G4\ngtk-application-prefer-dark-theme = {'true' if dark else 'false'}\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n")
    subprocess.run(["xprop", "-root", "-f", "_G4_APPEARANCE", "8u", "-set", "_G4_APPEARANCE", "dark" if dark else "light"])


def picture(name): time.sleep(.6); f = f"{PICTURES}/{name}.png"; subprocess.run(["import", "-window", "root", f]); print(f, flush=True)


def pictures():
    for dark in (False, True):
        look(dark); d = "dark" if dark else "light"
        start(A + "/news"); was_kept(); x("mousemove", 5, 5); picture(f"look-page-{d}"); address(A + "/other"); shows("Another page"); LATE["/news"] = 4; address(A + "/news"); x("mousemove", 5, 5); picture(f"look-shown-{d}"); shows("The news"); address(A + "/other"); shows("Another page")
        LATE.clear(); HOW["/news"] = lambda: other_layout("The news"); address(A + "/news"); until(lambda: "different" in now()["look"], 15); x("mousemove", 5, 5); picture(f"look-differs-{d}"); key("ctrl+comma"); time.sleep(1); picture(f"look-setting-{d}"); end()


def checks():
    print("-- when it's off", flush=True); start(A + "/news", on=False); time.sleep(7); ok(not kept() and not now()["keeping"], "nothing is kept until somebody wants it"); key("ctrl+comma"); time.sleep(1); box = "Show pages as they were while they load"; ok(widgets("GtkCheckButton", box), "the setting is there"); click(widgets("GtkCheckButton", box)[0]); key("Escape")
    print("-- a picture is kept", flush=True); address(A + "/other"); shows("Another page"); address(A + "/news"); shows("The news"); t = time.time(); ok(was_kept(12), f"switched on in Settings: {time.time() - t:.0f} s after the page came"); f = kept(); ok(stat.S_IMODE(os.stat(LOOKS).st_mode) == 0o700 and all(stat.S_IMODE(os.stat(LOOKS + "/" + n).st_mode) == 0o600 for n in f) and "news" not in " ".join(f), f"for its owner alone, and its name doesn't say what it is: {f[-1]}, {os.path.getsize(LOOKS + '/' + f[-1]) // 1024} KB")
    x("mousemove", 5, 5); time.sleep(.4); before = screen(); address(A + "/other"); shows("Another page")
    print("-- it's shown at once", flush=True); LATE["/news"] = 5; address(A + "/news"); time.sleep(.3); n = now(); x("mousemove", 5, 5); time.sleep(.3); after = screen(); ok(n["look"] == "The new one is loading." and re.fullmatch(r"at \d\d:\d\d", n["when"]), f"As it was {n['when']}. {n['look']}"); ok((d := below_line(before, after)) == 0, f"the same to the point as the page was, below the line ({d} points differ)")
    at(770, 122); key("a", "b"); at(470, 125); ok(now()["look"] and title() != "typed ab", "its field and its button do nothing"); ok(shows("The news", 12), "the new one takes over by itself"); time.sleep(.8); ok(title() == "The news", "and nothing was typed or pressed in it"); at(470, 125); ok(title() == "pressed 1", "now its button works")
    address(A + "/third"); shows("A third page"); address(A + "/news"); time.sleep(.3); at(170, 125); ok(until(lambda: title() == "Another page", 4), "a link in the picture works, and long before the page is there"); address(A + "/third"); shows("A third page"); address(A + "/news"); time.sleep(.3); at(170, 125, "click", 2); ok(until(lambda: len(titles()) == 2, 4) and now()["look"], "with the middle button: in a new tab"); shows("The news"); key("ctrl+Tab"); key("ctrl+w")
    t = time.time(); key("ctrl+r"); time.sleep(.4); ok(not now()["look"], "loaded again: what's there stays, without a picture over it"); shows("The news", 9); address(A + "/news"); time.sleep(.4); ok(not now()["look"], "so it does with its own address"); shows("The news", 9); address(A + "/third"); shows("A third page"); address(A + "/news"); time.sleep(.3); ok(now()["look"], "(it's there)"); key("Escape"); ok(not now()["look"], "Escape: it's gone"); end()

    print("-- when the page takes over", flush=True); start(A + "/news"); was_kept(); address(A + "/third"); shows("A third page"); HOW["/news"] = lambda: late_words("The news"); address(A + "/news"); time.sleep(2.5); ok(now()["look"] and title() == "The news", "the page has come, but shows nothing yet: the picture stays"); ok(shows("The news", 9), "it takes over once it has its words"); address(A + "/third"); shows("A third page")
    HOW["/news"] = lambda: news("The news", 3); address(A + "/news"); ok(shows("The news", 9), "other words in the same layout: it takes over"); address(A + "/third"); shows("A third page"); HOW["/news"] = lambda: "<title>Nearly nothing</title><h1>Nearly nothing</h1>"; address(A + "/news"); ok(until(lambda: "isn’t all there" in now()["look"], 12), f"it has less to show than before: {now()['look']}"); time.sleep(2); at(300, 12); ok(shows("Nearly nothing", 2), "a click on the line: there it is"); address(A + "/third"); shows("A third page"); HOW["/news"] = lambda: other_layout("Quite different"); address(A + "/news"); ok(until(lambda: "looks different" in now()["look"], 12), f"another layout: {now()['look']}"); time.sleep(3); ok(now()["look"], "it waits"); at(300, 12); ok(shows("Quite different", 2), "a click on the line: there it is"); address(A + "/third"); shows("A third page")
    start_over = lambda: (end(), start(A + "/news"), was_kept(), address(A + "/third"), shows("A third page")); start_over(); n = len(kept()); HOW["/news"] = "gone"; address(A + "/news"); ok(until(lambda: "didn’t come" in now()["look"], 9), f"it doesn't come: {now()['look']}"); at(300, 12); ok(shows("This page didn't open", 3), "a click on the line says why"); time.sleep(6); ok(len(kept()) == n, "the picture stays for the next time"); address(A + "/third"); shows("A third page"); address(A + "/news"); until(lambda: "didn’t come" in now()["look"], 9); HOW.clear(); address(A + "/news"); ok(shows("The news", 9), "it's tried again, and comes"); address(A + "/third"); shows("A third page")
    address(A + "/short"); shows("Where it moved to"); was_kept(more=2); address(A + "/third"); shows("A third page"); LATE["/short"] = 3; address(A + "/short"); time.sleep(.3); ok(now()["look"], "an address that leads to another one: that one's picture, before the server has answered"); ok(shows("Where it moved to", 9), "and it takes over"); address(A + "/third"); shows("A third page")
    HOW["/news"] = "moved"; address(A + "/news"); ok(shows("Where it moved to", 9), "it leads to another address now: no picture over that one"); address(A + "/third"); shows("A third page"); HOW.clear(); LATE["/news"] = 2; address(A + "/news"); do("press when it's over"); ok(until(lambda: title().startswith("pressed"), 12), "clicks at the moment it takes over, and 150 and 500 ms later"); time.sleep(.5); ok(title() == "pressed 1", f"only the last one counts: {title()}"); address(A + "/third"); shows("A third page")
    LATE["/news"] = 1; address(A + "/news"); t = time.time(); [at(500, 500) for _ in range(12)]; ok(now()["look"] or title() == "The news", f"clicked again and again for {time.time() - t:.0f} s"); ok(shows("The news", 5) and title() == "The news", "it waited until that was over"); end()
    start(A + "/place"); time.sleep(1); at(500, 400, *["click", 5] * 6); y = title(); ok(y.startswith("at ") and was_kept(12), f"a page scrolled down, {y}"); address(A + "/third"); shows("A third page"); LATE["/place"] = 1; address(A + "/place"); ok(now()["look"], "opened again: its picture") and ok(shows(y, 12), f"it takes over at the same place: {title()}"); end()

    print("-- what it costs", flush=True); start(A + "/news"); was_kept(); address(A + "/third"); shows("A third page"); HOW["/news"] = lambda: builds("The news"); n = now()["painted"]; address(A + "/news"); time.sleep(5); s = now(); ok(s["look"] == "The new one is loading.", f"a page that has loaded but is still building itself up, and draws all the time: {s['look']}"); ok(shows("The news", 12), "it takes over when it's done"); ok((d := now()["painted"] - n) == 1, f"the picture was painted once ({d})")
    address(A + "/works"); shows("At work"); n = len(kept()); time.sleep(6.5); ok(len(kept()) == n and now()["keeping"], "a page that's still at work isn't kept yet"); ok(was_kept(12), "but once it rests"); address(A + "/menu"); shows("With a menu"); ok(was_kept(12), "a page with 300 links in a menu that isn't open"); address(A + "/third"); shows("A third page"); LATE["/menu"] = 4; address(A + "/menu"); time.sleep(.3); at(470, 125); time.sleep(.6); ok(now()["look"], "in its picture they don't do anything"); at(170, 125); ok(until(lambda: title() == "Another page", 3), "and the one that's seen does"); end()

    print("-- never kept", flush=True); start(A + "/news"); was_kept(); n = len(kept())
    for path, name, why in (("/secret", "Not to be stored", "its server says no-store"), ("/password", "Log in", "a field for a password"), ("/card", "Pay", "a field for a card's number"), ("/frame", "Log in, in a frame", "a password's field in a frame"), ("/nowhere", "not there", "a page that isn't there")): address(A + path); shows(name); time.sleep(6.5); ok(len(kept()) == n and not now()["keeping"], why)
    address(A + "/form"); shows("A form"); was_kept(); n = len(kept()); at(170, 185); ok(shows("The answer"), "(a form is sent)"); time.sleep(6.5); ok(len(kept()) == n, "the answer to a form"); address(A + "/form2"); shows("Another form"); was_kept(); n = len(kept()); at(170, 185); ok(shows("Where it moved to"), "(another form, that leads to another address)"); time.sleep(6.5); ok(len(kept()) == n, "where a form leads to"); address(A + "/third"); shows("A third page"); do("private"); time.sleep(.5); ok("private: 1 1 0" in open(T + "/log", errors="replace").read(), "a private window's page, if there were one"); at(770, 122); key("a", "b"); time.sleep(7); ok(title() == "typed ab" and len(kept()) == n, "a page that somebody has typed into")
    address(A + "/other"); shows("Another page"); e = time.time() + 6; [at(500, 400, "click", 5 if i % 2 else 4) for i in range(24)]; ok(len(kept()) == n, "not while somebody scrolls"); ok(was_kept(9), "but afterwards"); n = len(kept()); HOW["/other"] = "no-store"; address(A + "/third"); shows("A third page"); time.sleep(6); n = len(kept()); address(A + "/other"); shows("Another page"); ok(until(lambda: len(kept()) == n - 1, 9), "one that isn't to be stored any more: its picture goes"); HOW["/news"] = "broken"; n = len(kept()); address(A + "/news"); time.sleep(7); ok(len(kept()) == n, "a server in trouble: the picture stays"); end()

    print("-- cleared", flush=True); start(A + "/news"); was_kept(); address(B + "/news"); shows("The news"); was_kept(); ok(len(kept()) == 2, "two sites"); click(widgets("GtkMenuButton")[0]); time.sleep(.5); click(widgets("GtkAccelLabel", "Clear cookies and website data…")[0]); time.sleep(.6); click(widgets("GtkButton", "Only localhost")[0]); ok(until(lambda: len(kept()) == 1, 3), "one site's data cleared: its pictures are gone, the other's stay"); address(A + "/other"); shows("Another page"); was_kept()
    click(widgets("GtkMenuButton")[0]); time.sleep(.5); click(widgets("GtkAccelLabel", "Clear history")[0]); ok(until(lambda: not kept(), 3), "Clear history: all of them"); address(A + "/news"); shows("The news"); was_kept(); click(widgets("GtkMenuButton")[0]); time.sleep(.5); click(widgets("GtkAccelLabel", "Clear cookies and website data…")[0]); time.sleep(.6); click(widgets("GtkButton", "All Websites")[0]); ok(until(lambda: not kept(), 3), "all websites' data: all of them"); address(A + "/other"); shows("Another page"); was_kept()
    for i, age in enumerate((300, 200, 100)): f = f"{LOOKS}/old{i}"; open(f, "wb").truncate(15 << 20); os.utime(f, (time.time() - age,) * 2)
    address(A + "/third"); shows("A third page"); ok(until(lambda: "old0" not in kept(), 9) and "old1" in kept() and "old2" in kept(), "more than 40 MB: the longest unused go"); key("ctrl+comma"); time.sleep(1); click(widgets("GtkCheckButton", box)[0]); ok(until(lambda: not kept(), 3), "switched off: all of them"); key("Escape"); address(A + "/news"); shows("The news"); time.sleep(6); ok(not kept(), "and no more are kept"); end()

    print("-- tabs, and what it must fit", flush=True); start(A + "/news"); was_kept(); address(A + "/third"); shows("A third page"); key("ctrl+t"); time.sleep(.5); LATE["/news"] = 3; address(A + "/news"); ok(until(lambda: now()["look"], 2), "in a new tab"); shows("The news"); key("ctrl+Tab"); do("the others sleep"); time.sleep(.5); key("ctrl+Tab"); ok(until(lambda: now()["look"], 2), "a tab that slept"); ok(shows("The news", 9), "it's awake"); end()
    start(A + "/news"); was_kept(); address(A + "/third"); shows("A third page"); LATE["/news"] = 2; key("ctrl+bracketleft"); ok(not now()["look"], "Back: no picture, it may be of another place on the page"); shows("The news", 9); address(A + "/third"); shows("A third page")
    look(True); time.sleep(1); address(A + "/news"); time.sleep(.4); ok(not now()["look"], "one of Light isn't shown in Dark"); look(False); shows("The news"); address(A + "/third"); shows("A third page"); key("ctrl+plus"); address(A + "/news"); time.sleep(.4); ok(not now()["look"], "nor at another zoom"); shows("The news"); key("ctrl+0"); address(A + "/third"); shows("A third page"); w = x("search", "--onlyvisible", "--class", "g4-browser").split()[0]; address(A + "/news"); time.sleep(.3); a = now()["look"]; x("windowsize", w, 860, 640); time.sleep(.6); ok(a and not now()["look"], "the window gets narrower: it goes"); shows("The news"); address(A + "/third"); shows("A third page"); address(A + "/news"); time.sleep(.4); ok(not now()["look"], "and isn't shown in a narrower window"); end()
    global ASKS; start(A + "/asks"); was_kept(); address(A + "/third"); shows("A third page"); ASKS = "<script>alert('words')</script>"; LATE["/asks"] = 1; address(A + "/asks"); a = now()["look"]; ok(until(lambda: not now()["look"], 6) and a, "a page that asks something itself: the picture goes, and the question is seen"); time.sleep(.5); key("Return"); ok(until(lambda: title() == "Asks" and not now()["look"], 5), "and can be answered"); ASKS = ""; end()
    ok("CRITICAL" not in open(T + "/log", errors="replace").read(), "no complaint from GTK or GLib")


asked = []
try:
    for d in (H + "/.cache", H + "/.config", T + "/share/themes"): os.makedirs(d)
    shutil.copytree(ROOT + "/branding/desktop/theme", T + "/share/themes/G4"); open(T + "/spy.c", "w").write(SPY); os.makedirs(T + "/part")
    flags = lambda p: shlex.split(subprocess.run("pkg-config --cflags --libs " + p, shell=True, capture_output=True, text=True).stdout)
    subprocess.run(["cc", "-O1", "-w", "-shared", "-fPIC", "-o", T + "/part/g4-page.so", ROOT + "/browser/page-part.c", *flags("webkit2gtk-4.1")], check=True)
    subprocess.run(["cc", "-O1", "-std=gnu11", "-w", f'-DANSWER="{ANSWER}"', f'-DFILTERS="{T}/none"', f'-DPAGE_PART="{T}/part"', "-I", ROOT + "/browser", "-o", T + "/g4-browser", T + "/spy.c", ROOT + "/browser/reader.c", *flags("webkit2gtk-4.1 libxml-2.0"), "-lm"], check=True)
    shutil.copytree(ROOT + "/apps/wm", T + "/wm"); subprocess.run("make -s clean; make -s -j2 CFLAGS=-O1", shell=True, cwd=T + "/wm", check=True, capture_output=True)
    open(T + "/fonts.conf", "w").write(f'<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd"><fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>{SHARE}/fonts/inter</dir><cachedir>{T}/fccache</cachedir></fontconfig>')
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}; env.update(HOME=H, XDG_DATA_DIRS=f"{T}/share:{SHARE}:/usr/local/share:/usr/share", FONTCONFIG_FILE=T + "/fonts.conf", WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", NO_AT_BRIDGE="1", G_MESSAGES_DEBUG="all", GSETTINGS_BACKEND="memory", LC_ALL="C.UTF-8")
    server = Quiet(("127.0.0.1", 0), Site); threading.Thread(target=server.serve_forever, daemon=True).start(); A = f"http://127.0.0.1:{server.server_port}"; B = f"http://localhost:{server.server_port}"
    look(False); wm = subprocess.Popen([T + "/wm/g4-wm"], env=env, stdout=open(T + "/wm.log", "w"), stderr=subprocess.STDOUT); time.sleep(2)
    if PICTURES: os.makedirs(PICTURES, exist_ok=True); pictures(); raise SystemExit
    checks()
finally:
    for p in (browser, wm):
        if p and p.poll() is None: p.kill()
    if (bad or sys.exc_info()[0] not in (None, SystemExit)) and os.path.exists(T + "/log"): print(open(T + "/log", errors="replace").read()[-1500:])
    shutil.rmtree(T, ignore_errors=True)
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
