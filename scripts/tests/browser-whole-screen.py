#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A page that takes the whole screen, as a film does (browser/wholescreen.h): the address, the tabs and the bookmarks go and come back as they were, the pointer goes after three seconds, the notice of whose page it is, and every way out. The real Browser with our window
manager on a virtual screen, with real keys and clicks; about three minutes.

  browser-whole-screen.py                     the checks; on Linux with WebKitGTK, Xvfb, xdotool, a compiler, and the build root's icons if they're there
  browser-whole-screen.py --pictures FOLDER   the window before, meanwhile and after
"""
import ctypes, http.server, json, os, shlex, shutil, signal, subprocess, sys, tempfile, threading, time, urllib.parse
sys.dont_write_bytecode = True
PICTURES = os.path.abspath(sys.argv[2]) if sys.argv[1:2] == ["--pictures"] else ""
if "WHOLE_TEST" not in os.environ:
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, WHOLE_TEST="1")).returncode)
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); T = tempfile.mkdtemp(prefix="whole-", dir=os.environ.get("TMPDIR", "/var/tmp")); H = T + "/home"; ANSWER = T + "/answer"; SHARE = os.path.expanduser("~/work/buildroot-ppc/usr/share"); bad = looked = 0; browser = wm = None

SPY = r"""#define main browser_main
#include "g4-browser.c"
#undef main
#include <gdk/gdkx.h>
static void tell(GtkWidget *w, gpointer f)
{
	GtkAllocation a; int x = 0, y = 0;
	if (!gtk_widget_get_window(w) || !gtk_widget_get_mapped(w)) return;
	gtk_widget_get_allocation(w, &a); gdk_window_get_origin(gtk_widget_get_window(w), &x, &y);
	fprintf(f, ",\n[\"%s\", %d, %d, %d, %d]", G_OBJECT_TYPE_NAME(w), x + (gtk_widget_get_has_window(w) ? 0 : a.x), y + (gtk_widget_get_has_window(w) ? 0 : a.y), a.width, a.height);
	if (GTK_IS_CONTAINER(w) && !WEBKIT_IS_WEB_VIEW(w)) gtk_container_forall(GTK_CONTAINER(w), tell, f);
}
static const char *notice_says(Browser *b)   /* its window, where it is, and its words */
{
	static char s[600]; GtkWidget *n = b->whole_notice; int x = 0, y = 0, w = 0, h = 0;
	if (!n || !gtk_widget_get_mapped(n)) return "null";
	GList *k = gtk_container_get_children(GTK_CONTAINER(gtk_bin_get_child(GTK_BIN(n)))); gdk_window_get_origin(gtk_widget_get_window(n), &x, &y); gtk_window_get_size(GTK_WINDOW(n), &w, &h);
	snprintf(s, sizeof s, "[%lu, %d, %d, %d, %d, \"%s\", \"%s\"]", (unsigned long)GDK_WINDOW_XID(gtk_widget_get_window(n)), x, y, w, h, gtk_label_get_text(k->data), gtk_label_get_text(k->next->data)); g_list_free(k); return s;
}
static gboolean asked(gpointer u)
{
	FILE *f = fopen(ANSWER ".new", "w"); fprintf(f, "{\"windows\": [null");
	for (GList *l = gtk_application_get_windows(GTK_APPLICATION(g_application_get_default())); l; l = l->next) {
		Browser *b = g_object_get_data(l->data, "browser"); if (!b) continue;
		WebKitWebView *v = current_view(b); GdkWindow *w = v ? gtk_widget_get_window(GTK_WIDGET(v)) : NULL; GdkCursor *c = w ? gdk_window_get_cursor(w) : NULL; GtkWidget *has = gtk_window_get_focus(l->data);
		fprintf(f, ", {\"whole\": %d, \"timers\": %d, \"pointer\": %d, \"focus\": \"%s\", \"title\": \"%s\", \"notice\": %s, \"shown\": [null", window_is_whole(b), b->whole_late || b->pointer_soon, !(c && gdk_cursor_get_cursor_type(c) == GDK_BLANK_CURSOR), has ? G_OBJECT_TYPE_NAME(has) : "", v && webkit_web_view_get_title(v) ? webkit_web_view_get_title(v) : "", notice_says(b));
		tell(gtk_bin_get_child(l->data), f); fprintf(f, "]}");
	}
	fprintf(f, "]}\n"); fclose(f); g_rename(ANSWER ".new", ANSWER); return TRUE;
}
static gboolean second(gpointer u) { new_tab(new_window(GTK_APPLICATION(g_application_get_default())), g_getenv("SECOND"), NULL, TRUE); return TRUE; }
static gboolean marks_bar(gpointer u) { bar_on = !bar_on; bars_again(); return TRUE; }
static gboolean large(gpointer u) { gtk_window_fullscreen(gtk_application_get_active_window(GTK_APPLICATION(g_application_get_default()))); return FALSE; }
int main(int argc, char **argv) { if (g_getenv("LARGE")) g_timeout_add(2500, large, NULL); g_unix_signal_add(SIGUSR2, asked, NULL); g_unix_signal_add(SIGWINCH, second, NULL); g_unix_signal_add(SIGHUP, marks_bar, NULL); return browser_main(argc, argv); }
"""
PAGE = """<!DOCTYPE html><title>%s</title><body style="margin: 0; background: #fff"><button style="position: fixed; inset: 0; width: 100%%; height: 100%%">to the whole screen</button><input style="position: fixed; left: 9px; top: 9px"><select style="position: fixed; left: 380px; top: 20px; width: 260px"><option>a list<option>over<option>the notice<option>to hide it</select><script>
const name = "%s", film = document.documentElement; let sizes = 0; const say = () => { document.title = name + " " + innerWidth + " x " + innerHeight + (document.fullscreenElement ? " whole" : "") + " typed " + document.querySelector("input").value; }; onresize = () => { sizes++; fetch("/size?" + name + "-" + innerWidth + "x" + innerHeight); say(); }; document.onfullscreenchange = say; oninput = say;
document.querySelector("button").onclick = () => { if (!document.fullscreenElement) film.requestFullscreen(); else if (name === "leaves") document.exitFullscreen(); else if (name === "hangs") for (;;); else if (name === "goes") location.href = "/after"; else if (name === "asks") location.href = "/never"; else if (name === "lists") document.querySelector("select").showPicker(); else if (name === "far") location.href = "http://localhost:" + location.port + "/after"; else if (name === "arrows") setTimeout(() => { document.querySelector("button").style.cursor = "crosshair"; document.querySelector("button").style.top = "1px"; }, 4500); };
</script>"""


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1; return good


def until(what, seconds=15):
    end = time.time() + seconds
    while time.time() < end:
        if what(): return True
        time.sleep(.1)
    return False


sizes = []
class Site(http.server.BaseHTTPRequestHandler):
    def do_GET(s):
        name, _, rest = s.path[1:].partition("?"); rest and sizes.append(rest); name == "never" and time.sleep(60); body = (PAGE % (name, name)).encode(); s.send_response(200); s.send_header("Content-Type", "text/html; charset=utf-8"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)
    def log_message(s, *a): pass


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()
def key(*k): x("key", "--delay", 60, *k); time.sleep(.35)
def click(px=500, py=500): x("mousemove", px, py); time.sleep(.15); x("click", 1)


def now(which=0):
    if os.path.exists(ANSWER): os.unlink(ANSWER)
    os.kill(browser.pid, signal.SIGUSR2); until(lambda: os.path.exists(ANSWER)); w = [w for w in json.load(open(ANSWER))["windows"] if w]
    return w[which] if which < len(w) else None


def shown(which=0): return [w for w in now(which)["shown"] if w]                       # what's there, and where
def title(): n = now(); return n["title"] if n else ""
def is_whole(): n = now(); return n["whole"] and " whole" in n["title"]
def is_small(): n = now(); return not n["whole"] and " whole" not in n["title"]
def page_only(which=0): return [w[0] for w in shown(which) if w[0] not in ("GtkBox", "GtkNotebook")] == ["WebKitWebView"] and next(w for w in shown(which) if w[0] == "WebKitWebView")[1:] == [0, 0, 1024, 768]


def pages():     # the page processes of this test's Browser
    out = []
    for p in filter(str.isdigit, os.listdir("/proc")):
        try:
            if open(f"/proc/{p}/comm").read().strip() == "WebKitWebProces" and f"HOME={H}\0" in open(f"/proc/{p}/environ").read(): out.append(int(p))
        except OSError: pass
    return out


def start(*names): start_(names, *(f"{SITE}/{n}" for n in names))
def start_(names, *addresses):
    global browser
    names = [names] if isinstance(names, str) else names; browser = subprocess.Popen([T + "/g4-browser", *addresses], env=dict(env, SECOND=SITE + "/second"), stdout=open(T + "/log", "a"), stderr=subprocess.STDOUT)
    ok(until(lambda: x("search", "--onlyvisible", "--class", "g4-browser") and now() and title().startswith(names[0]), 40), f"({' and '.join(names)}: there)"); time.sleep(1.2)


def end(): browser.terminate(); browser.wait(20); until(lambda: not pages(), 5); [os.kill(p, signal.SIGKILL) for p in pages()]
def go(): sizes.clear(); click(); good = until(is_whole, 8); time.sleep(.7); return good
def back_as(before, seconds=5): good = until(lambda: is_small() and shown() == before, seconds); good or print("      now", now()); return good
def out(name, how, before, seconds=5): ok(go() and page_only(), f"{name}: the page alone has the whole screen"); how(); ok(back_as(before, seconds) and not now()["timers"] and now()["pointer"], f"{name}: out of it, and the window is as it was")


def above():   # the windows of the screen that are there, the uppermost last
    X = ctypes.CDLL("libX11.so.6"); X.XOpenDisplay.restype = ctypes.c_void_p; X.XDefaultRootWindow.restype = ctypes.c_ulong; d = ctypes.c_void_p(X.XOpenDisplay(None)); r, p, k, n = ctypes.c_ulong(), ctypes.c_ulong(), ctypes.POINTER(ctypes.c_ulong)(), ctypes.c_uint()
    X.XQueryTree(d, ctypes.c_ulong(X.XDefaultRootWindow(d)), *map(ctypes.byref, (r, p, k, n))); a = (ctypes.c_long * 40)(); out = [q for q in k[:n.value] if X.XGetWindowAttributes(d, ctypes.c_ulong(q), a) and ctypes.cast(a, ctypes.POINTER(ctypes.c_int))[23] == 2]; X.XCloseDisplay(d); return out   # map_state


def notice(): return now()["notice"]
def notices():
    host = SITE[7:]; how = "Press Escape to leave full screen."; print("-- the notice: whose page it is, and how to leave", flush=True); start("one"); ok(notice() is None, "in the window: none"); click(); until(is_whole, 8); t = time.time(); n = notice()
    ok(n and n[5:] == [host, how], f"it says {n and n[5:]}"); ok(n and abs(n[1] + n[3] / 2 - 512) < 2 and 0 < n[2] < 60, f"at the top, in the middle: {n and n[1:5]}"); ok(n and above()[-1] == n[0], "and above everything"); time.sleep(max(0, 1.8 - (time.time() - t))); ok(notice() is not None, "still there two seconds later"); ok(until(lambda: notice() is None, 3) and time.time() - t < 4.5, f"gone after {time.time() - t:.1f} s, and the page has the screen: {is_whole()}")
    key("Escape"); until(is_small, 5); go(); ok(notice() is not None, "once more to full screen: it's there again"); key("Escape"); ok(until(lambda: is_small() and notice() is None, 5), "Escape: it goes along"); go(); key("ctrl+w"); ok(until(lambda: browser.poll() is not None, 10) and browser.returncode == 0, "the window closed meanwhile: no harm")
    start("leaves"); click(); until(is_whole, 8); n = notice(); n and click(n[1] + n[3] // 2, n[2] + n[4] // 2); ok(n and until(is_small, 5), "a click on it reaches the page"); end()
    start("lists"); click(); until(is_whole, 8); time.sleep(.2); click(500, 600); time.sleep(.6); n = notice(); a = above(); ok(n and a[-1] == n[0], f"a page opens a list at the same place: the notice is above it ({len(a)} windows)"); time.sleep(3.2); key("Escape"); time.sleep(.5); key("Escape"); until(is_small, 5); end()
    X = ctypes.CDLL("libX11.so.6"); X.XOpenDisplay.restype = ctypes.c_void_p; X.XDefaultRootWindow.restype = X.XCreateSimpleWindow.restype = X.XInternAtom.restype = ctypes.c_ulong; d = ctypes.c_void_p(X.XOpenDisplay(None))
    X.XSetSelectionOwner(d, ctypes.c_ulong(X.XInternAtom(d, b"_NET_WM_CM_S0", 0)), ctypes.c_ulong(X.XCreateSimpleWindow(d, ctypes.c_ulong(X.XDefaultRootWindow(d)), 0, 0, 1, 1, 0, 0, 0)), 0); X.XSync(d, 0); start("one"); go(); n = notice(); a = (ctypes.c_int * 60)()   # as with a compositor
    ok(n and X.XGetWindowAttributes(d, ctypes.c_ulong(n[0]), a) and a[5] == X.XDefaultDepth(d, 0), f"with a compositor: it isn't see-through ({a[5]} bits a point), or the compositor would draw the whole screen for each picture of a film"); end(); X.XCloseDisplay(d)
    start("asks"); click(); until(is_whole, 8); click(500, 600); time.sleep(.5); n = now(); ok(n["notice"][5] == host if n["whole"] and n["notice"] else not n["whole"], "a page asks for another address and stays: " + (f"it's still called {n['notice'][5]}" if n["whole"] and n["notice"] else "it has lost the screen at once" if not n["whole"] else "nothing says whose it is")); end()
    f = H + "/a film & more.html"; open(f, "w").write(PAGE % ("disk", "disk")); start_("disk", "file://" + urllib.parse.quote(f)); click(); until(is_whole, 8); n = notice(); ok(n and n[5] == "a film & more.html", f"a page from the disk: {n and n[5]}"); end()


def picture(name): time.sleep(.5); f = f"{PICTURES}/{name}.png"; subprocess.run(["import", "-window", "root", f]); print(f, flush=True)


def checks():
    if os.environ.get("ONLY") == "notice": notices(); return
    print("-- there and back", flush=True); start("one"); b = shown(); ok(go() and page_only(), f"the page alone: {[w for w in shown() if w[0] == 'WebKitWebView']}"); ok(sizes[-1:] == ["one-1024x768"] and len(sizes) == 1, f"laid out once: {sizes}"); sizes.clear(); key("Escape"); ok(back_as(b), "Escape: as it was"); ok(len(sizes) == 1, f"laid out once: {sizes}")
    out("Ctrl and F", lambda: key("ctrl+f"), b); out("Command and F", lambda: key("super+f"), b); out("F", lambda: key("f"), b); ok(go(), "again"); key("ctrl+l"); ok(back_as(b) and now()["focus"] == "GtkEntry", f"Ctrl and L: as it was, and the address box has the keyboard ({now()['focus']})")
    click(100, 700); ok(until(is_whole), "again, from the page"); key("Escape"); back_as(b); end()
    print("-- bookmarks, two tabs and a search", flush=True); start("one", "leaves"); os.kill(browser.pid, signal.SIGHUP); time.sleep(.6); key("ctrl+f"); time.sleep(.5); b = shown(); ok(sum(w[0] == "GtkSearchBar" for w in b) == 1, "(they're there)"); out("with all of them", lambda: key("Escape"), b)
    ok(go() and page_only(), "again"); key("ctrl+Tab"); ok(until(lambda: title().startswith("leaves") and not now()["whole"]) and any(w[0] == "GtkEntry" for w in shown()), "another tab: it's in front, with the bars"); time.sleep(2.5); key("ctrl+Tab"); ok(back_as(b), "and the first one is as it was")
    key("ctrl+Tab"); time.sleep(.5); b = shown(); out("the page leaves by itself", click, b); go(); os.kill(browser.pid, signal.SIGHUP); time.sleep(.5); os.kill(browser.pid, signal.SIGHUP); time.sleep(.5); ok(page_only(), "the bookmarks bar put away and out again meanwhile: not seen"); key("Escape"); ok(back_as(b), "and there afterwards")
    ok(go(), "again"); key("ctrl+w"); ok(until(lambda: title().startswith("one") and not now()["whole"]) and any(w[0] == "GtkEntry" for w in shown()), "its tab is closed: the other one is there, with the bars"); end()
    print("-- a page that goes elsewhere", flush=True); start("goes"); b = shown(); go(); click(); ok(until(lambda: title().startswith("after")) and back_as(b), "the next page has the window as it was"); end()
    start("far"); b = shown(); old = pages(); go(); click(); ok(until(lambda: title().startswith("after")) and back_as(b), f"the next page is another site's: the same (in {'another' if pages() != old else 'the same'} process)"); end()
    print("-- a page that doesn't answer", flush=True); start("hangs"); b = shown(); go(); click(); time.sleep(.5); t = time.time(); key("Escape"); ok(until(lambda: not now()["whole"] and shown() == b, 6), f"Escape: out of it after {time.time() - t:.1f} s"); end()
    print("-- a page that ends", flush=True); start("one"); b = shown(); go(); os.kill(pages()[0], signal.SIGKILL); ok(until(lambda: not now()["whole"] and shown() == b, 6), "the window is as it was"); end()
    print("-- the Browser is left meanwhile", flush=True)
    for k in ("ctrl+q", "ctrl+w"): start("one"); go(); key(k); ok(until(lambda: browser.poll() is not None, 10) and browser.returncode == 0, f"{k} from the whole screen: it ends, with {browser.poll()}")
    print("-- the pointer", flush=True); start("arrows"); b = shown(); go(); x("mousemove", 600, 600); time.sleep(2); ok(now()["pointer"], "after 2 s: there"); time.sleep(2); n = now(); ok(not n["pointer"] and not n["timers"], "after 4 s: gone, and no timer runs"); x("mousemove", 610, 610); time.sleep(.2); ok(now()["pointer"], "moved: there")
    click(); time.sleep(6); ok(not now()["pointer"], "the page wants another one meanwhile: it stays away"); x("mousemove", 620, 620); time.sleep(.4); ok(now()["pointer"], "until it's moved"); key("Escape"); back_as(b); time.sleep(4); ok(now()["pointer"], "in the window it's always there"); end()
    print("-- another window", flush=True); start("one"); os.kill(browser.pid, signal.SIGWINCH); ok(until(lambda: now(1) and now()["title"].startswith("second")), "(it's there)"); time.sleep(1); b = shown(); c = shown(1); ok(go() and page_only(), "one has the whole screen"); ok(shown(1) == c, "the other is as it was"); key("Escape"); ok(back_as(b) and shown(1) == c, "both as they were"); end()
    print("-- a window that was as large before", flush=True); env["LARGE"] = "1"; start("one"); ok(until(lambda: now()["whole"], 8), "(it is)"); time.sleep(.6); b = shown(); ok(any(v[0] == "GtkEntry" for v in b), "with its bars"); go(); ok(page_only(), "the page alone"); key("Escape"); ok(until(lambda: now()["whole"] and shown() == b, 5), "out of it: as large as before, with its bars"); end()
    for n in ("goes", "far"): start(n); until(lambda: now()["whole"], 8); time.sleep(.6); b = shown(); go(); ok(page_only(), "the page alone"); click(); ok(until(lambda: title().startswith("after") and now()["whole"] and shown() == b, 5), f"{n}: the next page has the bars"); end()
    start("one"); until(lambda: now()["whole"], 8); time.sleep(.6); b = shown(); go(); ok(page_only(), "the page alone"); os.kill(pages()[0], signal.SIGKILL); ok(until(lambda: now()["whole"] and shown() == b, 6), "the page ends: the bars are there"); end()
    del env["LARGE"]; notices()
    said = [l for l in open(T + "/log", errors="replace").read().split("\n") if "CRITICAL" in l or "g4-browser" in l and "WARNING" in l]; ok(not said, f"no complaint from GTK {said[:3]}")


try:
    for d in (H + "/.cache", H + "/.config/gtk-3.0", T + "/share/themes"): os.makedirs(d)
    shutil.copytree(ROOT + "/branding/desktop/theme", T + "/share/themes/G4"); open(T + "/spy.c", "w").write(SPY); flags = shlex.split(subprocess.run("pkg-config --cflags --libs webkit2gtk-4.1 libxml-2.0", shell=True, capture_output=True, text=True).stdout)
    open(H + "/.config/gtk-3.0/settings.ini", "w").write("[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-enable-animations = false\n")
    subprocess.run(["cc", "-O1", "-std=gnu11", "-w", f'-DANSWER="{ANSWER}"', f'-DFILTERS="{T}/none"', "-I", ROOT + "/browser", "-o", T + "/g4-browser", T + "/spy.c", ROOT + "/browser/reader.c", *flags, "-lm"], check=True)
    shutil.copytree(ROOT + "/apps/wm", T + "/wm"); subprocess.run("make -s clean; make -s -j2 CFLAGS=-O1", shell=True, cwd=T + "/wm", check=True, capture_output=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}; env.update(HOME=H, XDG_DATA_DIRS=f"{T}/share:{SHARE}:/usr/local/share:/usr/share", WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", NO_AT_BRIDGE="1", GSETTINGS_BACKEND="memory", LC_ALL="C.UTF-8")
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start(); SITE = f"http://127.0.0.1:{server.server_port}"
    wm = subprocess.Popen([T + "/wm/g4-wm"], env=env, stdout=open(T + "/wm.log", "w"), stderr=subprocess.STDOUT); time.sleep(2)
    if PICTURES: os.makedirs(PICTURES, exist_ok=True); start("one", "leaves"); picture("1-before"); go(); picture("2-notice"); time.sleep(4); picture("2-whole"); key("Escape"); time.sleep(1); picture("3-after"); end(); raise SystemExit
    checks()
finally:
    for p in (browser, wm):
        if p and p.poll() is None: p.kill()
    for p in pages(): os.kill(p, signal.SIGKILL)
    if (bad or sys.exc_info()[0] not in (None, SystemExit)) and os.path.exists(T + "/log"): print(open(T + "/log", errors="replace").read()[-1500:])
    shutil.rmtree(T, ignore_errors=True)
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
