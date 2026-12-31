#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The Browser's settings window (browser/settings.h): opened with Ctrl+comma and from the menu, each control moved with the keyboard alone and with the mouse, settings.ini read after
each, and what a page opened after that is started with. Two processors, a crash with the compiler, the menu's JIT switched off, a disk that's too small for the step that's chosen.
The real Browser with our window manager and theme on a virtual screen; a few lines around it say where its controls are and what they show.

  browser-settings.py                     the checks, some five minutes; on Linux with WebKitGTK, Xvfb, xdotool, a compiler, and the build root's fonts and icons if it's there
  browser-settings.py --pictures FOLDER   the window over a page, at 1024 x 768 and 1440 x 960, light and dark
"""
import glob, http.server, json, os, re, shlex, shutil, signal, subprocess, sys, tempfile, threading, time
PICTURES = os.path.abspath(sys.argv[2]) if sys.argv[1:2] == ["--pictures"] else ""; SIZE = os.environ.get("SETTINGS_TEST")
if not SIZE:
    done = [subprocess.run(["xvfb-run", "-a", "-s", f"-screen 0 {s}x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, SETTINGS_TEST=s)).returncode for s in (["1024x768", "1440x960"] if PICTURES else ["1024x768"])]
    sys.exit(max(done))
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); T = tempfile.mkdtemp(prefix="settings-", dir=os.environ.get("TMPDIR", "/var/tmp")); bad = looked = 0; browser = wm = None
H = T + "/home"; INI = H + "/.config/g4-browser/settings.ini"; STORE = H + "/.cache/g4-browser/scripts"; ANSWER = T + "/controls"; SHARE = os.path.expanduser("~/work/buildroot-ppc/usr/share")
STEPS = [0, 64, 128, 256, 512, 1024, 2048, 4096]; WORD = {"Automatic": "auto", "Off": "off"}

SPY = r"""#define main browser_main
#include "g4-browser.c"
#undef main
static GObject *seen; static int gone;
static void forgotten(gpointer d, GObject *o) { gone++; seen = NULL; }
static void tell(GtkWidget *w, gpointer f)
{
	GtkAllocation a; int x = 0, y = 0; const char *t = GTK_IS_BUTTON(w) ? gtk_button_get_label(GTK_BUTTON(w)) : GTK_IS_LABEL(w) ? gtk_label_get_text(GTK_LABEL(w)) : "";
	if (GTK_IS_MENU_ITEM(w)) t = gtk_menu_item_get_label(GTK_MENU_ITEM(w));
	if (!gtk_widget_get_window(w)) return;
	gtk_widget_get_allocation(w, &a); gdk_window_get_origin(gtk_widget_get_window(w), &x, &y); g_autofree char *q = g_strescape(t ? t : "", "\303\342\200\231\246");
	if (GTK_IS_RANGE(w)) { GdkRectangle s; gtk_range_get_range_rect(GTK_RANGE(w), &s); a.x += s.x; a.y += s.y; a.width = s.width; a.height = s.height; }
	fprintf(f, "{\"kind\": \"%s\", \"text\": \"%s\", \"x\": %d, \"y\": %d, \"w\": %d, \"h\": %d, \"shown\": %d, \"can\": %d, \"focus\": %d, \"value\": %g}\n", G_OBJECT_TYPE_NAME(w), q, x + (gtk_widget_get_has_window(w) ? 0 : a.x), y + (gtk_widget_get_has_window(w) ? 0 : a.y), a.width, a.height,
	        gtk_widget_get_mapped(w), gtk_widget_is_sensitive(w), gtk_widget_has_focus(w), GTK_IS_RANGE(w) ? gtk_range_get_value(GTK_RANGE(w)) : GTK_IS_TOGGLE_BUTTON(w) ? gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)) : 0);
	if (GTK_IS_CONTAINER(w) && !GTK_IS_BUTTON(w) && !GTK_IS_MENU_ITEM(w)) gtk_container_forall(GTK_CONTAINER(w), tell, f);
}
static gboolean asked(gpointer u)
{
	FILE *f = fopen(ANSWER ".new", "w"); fprintf(f, "{\"window\": %d, \"gone\": %d}\n", prefs.window != NULL, gone);
	if (prefs.window) { if (!seen) g_object_weak_ref(seen = G_OBJECT(prefs.window), forgotten, NULL); tell(gtk_bin_get_child(GTK_BIN(prefs.window)), f); }
	else for (GList *l = gtk_window_list_toplevels(); l; l = l->next) if (GTK_IS_BIN(l->data) && gtk_widget_get_mapped(l->data) && gtk_bin_get_child(l->data)) tell(gtk_bin_get_child(l->data), f);
	fclose(f); g_rename(ANSWER ".new", ANSWER); return TRUE;
}
int main(int argc, char **argv) { g_unix_signal_add(SIGUSR2, asked, NULL);   /* (the engine has SIGUSR1) */ return browser_main(argc, argv); }
"""


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1; return good


def until(what, seconds=20):
    end = time.time() + seconds
    while time.time() < end:
        if what(): return True
        time.sleep(.1)
    return False


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()
def key(*k): x("key", "--delay", 60, *k); time.sleep(.35)
def setting(k): m = re.search(rf"^{k}=(.*)$", open(INI).read() if os.path.exists(INI) else "", re.M); return m[1] if m else None


def controls():     # what the settings window has (or, while it's closed, the Browser's own windows)
    if os.path.exists(ANSWER): os.unlink(ANSWER)
    os.kill(PID, signal.SIGUSR2); until(lambda: os.path.exists(ANSWER)); lines = [json.loads(l) for l in open(ANSWER)]; return lines[0], [c for c in lines[1:] if c["shown"]]


def one(kind, text=None): return next(c for c in controls()[1] if c["kind"] == kind and (text is None or c["text"] == text))
def words(): return " | ".join(c["text"] for c in controls()[1] if c["kind"] == "GtkLabel" and c["text"])
def amount(): return next(c["text"] for c in controls()[1] if re.fullmatch(r"\d+ [MG]B|None", c["text"]))
def is_open(): return controls()[0]["window"]
def chosen(): return next(c["text"] for c in controls()[1] if c["kind"] == "GtkRadioButton" and c["text"] in WORD and c["value"])
def click(c, dx=None): x("mousemove", c["x"] + (c["w"] // 2 if dx is None else dx), c["y"] + c["h"] // 2); time.sleep(.2); x("click", 1); time.sleep(.5)
def front(): x("windowactivate", "--sync", x("search", "--onlyvisible", "--name", "^Settings$").split("\n")[-1]); time.sleep(.4)


def pages():     # the page processes of this test's Browser, the newest last
    out = []
    for p in filter(str.isdigit, os.listdir("/proc")):
        try:
            if open(f"/proc/{p}/comm").read().strip() == "WebKitWebProces" and f"HOME={H}\0" in open(f"/proc/{p}/environ").read(): out.append((int(open(f"/proc/{p}/stat").read().rsplit(")", 1)[1].split()[19]), int(p)))
        except OSError: pass
    return [p for _, p in sorted(out)]


def new_page():     # a new tab with a page: what its process has
    global here
    old = pages(); here += 1; page = f"{T}/p{here}.html"; open(page, "w").write(f"<!DOCTYPE html><title>page {here}</title><p>{here}")
    subprocess.run([T + "/g4-browser", "file://" + page], env=env, timeout=60, capture_output=True); until(lambda: set(pages()) - set(old), 60); time.sleep(1.5); n = [p for p in pages() if p not in old]
    e = dict(v.split("=", 1) for v in open(f"/proc/{n[-1]}/environ").read().split("\0") if "=" in v) if n else {}
    if is_open(): front()
    return {"compiler": " ".join(e.get(k, "") for k in ("JSC_useBaselineJIT", "WEBKIT_COMPILER_SHARE_KB")).strip() or "off", "store": e.get("WEBKIT_SCRIPT_CACHE_DIR"), "mb": e.get("WEBKIT_SCRIPT_CACHE_SIZE_MB")} if n else {"compiler": "no page", "store": "", "mb": "0"}


def has(p):     # what a page's process was started with: the compiler's part
    e = dict(v.split("=", 1) for v in open(f"/proc/{p}/environ").read().split("\0") if "=" in v); return " ".join(e.get(k, "") for k in ("JSC_useBaselineJIT", "WEBKIT_COMPILER_SHARE_KB")).strip() or "off"


def worked(): return {p: sum(map(int, open(f"/proc/{p}/stat").read().rsplit(")", 1)[1].split()[11:13])) for p in pages()}


class Links(http.server.BaseHTTPRequestHandler):     # every page has three seconds of work for its process, so that one can tell which it is
    asked = []

    def do_GET(s):
        n = s.path[1:]; Links.asked.append(n); a, b = (f"http://{h}:{s.server.server_port}" for h in (["localhost", "127.0.0.1"] if s.headers["Host"].startswith("localhost") else ["127.0.0.1", "localhost"]))
        rows = [f"href='{a}/same'", f"href='{b}/other'", f"href='{a}/blank' target=_blank", f"href='{b}/blank-other' target=_blank", f"href='#' onclick='window.open(\"{a}/opened\"); return false'", f"href='#' onclick='window.open(\"{b}/opened-other\"); return false'"]
        body = ("<!DOCTYPE html><title>%s</title><style>* { margin: 0 } a { display: block; height: 50px }</style>%s<script>setTimeout(function () { var t = Date.now(); while (Date.now() - t < 3000); }, 700)</script>" % (n, "".join(f"<a {r}>{r.split('/')[-1]}</a>" for r in rows))).encode()
        s.send_response(200); s.send_header("Content-Type", "text/html"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)

    def log_message(s, *a): pass


def start(ini=None, processors=1):
    shutil.rmtree(H + "/.config/g4-browser", ignore_errors=True); os.makedirs(H + "/.config/g4-browser")
    if ini: open(INI, "w").write(ini)
    again(processors)


def again(processors=1):
    global browser, PID
    cpus = ",".join(map(str, sorted(os.sched_getaffinity(0))[-processors:])); browser = subprocess.Popen(["taskset", "-c", cpus, T + "/g4-browser", f"file://{T}/first.html"], env=env, stdout=open(T + "/log", "a"), stderr=subprocess.STDOUT); PID = browser.pid
    until(lambda: x("search", "--onlyvisible", "--class", "g4-browser") and pages(), 60); time.sleep(2.5)


def end(): browser.terminate(); browser.wait(20); until(lambda: not pages())
def settings():     # opened, and with Tab past what the Browser opens with (browser-start-page.py's), to the compiler
    key("ctrl+comma"); there = until(is_open, 8)
    for _ in range(6):
        if any(c["focus"] and c["text"] in WORD for c in controls()[1]): break
        key("Tab")
    return there


def look(dark):
    os.makedirs(H + "/.config/gtk-3.0", exist_ok=True)
    open(H + "/.config/gtk-3.0/settings.ini", "w").write(f"[Settings]\ngtk-theme-name = G4\ngtk-application-prefer-dark-theme = {'true' if dark else 'false'}\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n")
    subprocess.run(["xprop", "-root", "-f", "_G4_APPEARANCE", "8u", "-set", "_G4_APPEARANCE", "dark" if dark else "light"])     # (what g4-settingsd tells the window manager on a Mac)


def free_mb(): s = os.statvfs(H); return s.f_bavail * s.f_frsize / 2**20
def store(mb): os.makedirs(STORE + "/0a1b2c3d", exist_ok=True); open(STORE + "/0a1b2c3d/a.jsbc", "wb").truncate(mb << 20)


here = 0
try:
    os.makedirs(H + "/.cache"); os.makedirs(T + "/share/themes"); shutil.copytree(ROOT + "/branding/desktop/theme", T + "/share/themes/G4"); open(T + "/spy.c", "w").write(SPY)
    open(T + "/first.html", "w").write("<!DOCTYPE html><title>The first page</title><h1>The first page</h1>" + "<p>Some words that fill a page, so that there's something behind the window.</p>" * 12)
    flags = shlex.split(subprocess.run("pkg-config --cflags --libs webkit2gtk-4.1 libxml-2.0", shell=True, capture_output=True, text=True).stdout)
    subprocess.run(["cc", "-O1", "-std=gnu11", "-w", f'-DANSWER="{ANSWER}"', "-I", ROOT + "/browser", "-o", T + "/g4-browser", T + "/spy.c", ROOT + "/browser/reader.c", *flags, "-lm"], check=True)
    shutil.copytree(ROOT + "/apps/wm", T + "/wm"); subprocess.run("make -s clean; make -s -j2 CFLAGS=-O1", shell=True, cwd=T + "/wm", check=True, capture_output=True)
    open(T + "/fonts.conf", "w").write(f'<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd"><fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>{SHARE}/fonts/inter</dir><cachedir>{T}/fccache</cachedir></fontconfig>')
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}; env.update(HOME=H, XDG_DATA_DIRS=f"{T}/share:{SHARE}:/usr/local/share:/usr/share", FONTCONFIG_FILE=T + "/fonts.conf", WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", NO_AT_BRIDGE="1", GSETTINGS_BACKEND="memory", LC_ALL="C.UTF-8")
    look(False); wm = subprocess.Popen([T + "/wm/g4-wm"], env=env, stdout=open(T + "/wm.log", "w"), stderr=subprocess.STDOUT); time.sleep(2)

    if PICTURES:
        os.makedirs(PICTURES, exist_ok=True)
        for dark in (False, True):
            look(dark)
            for name, ini, processors in (("automatic", "[engine]\ncompiler=auto\n", 1), ("4gb", "[engine]\ncompiler=off\nscripts-mb=4096\n", 1), ("two-processors", "", 2)):
                store(37); start(ini, processors); settings(); time.sleep(1.5); x("mousemove", 5, 5); time.sleep(.5); f = f"{PICTURES}/{SIZE}-{'dark' if dark else 'light'}-{name}.png"; subprocess.run(["import", "-window", "root", f]); print(f, flush=True); end()
        raise SystemExit

    default = {"OFF": "Off", "AUTO": "Automatic"}[re.search(r"#define COMPILER_DEFAULT COMPILER_(\w+)", open(ROOT + "/browser/compiler.h").read())[1]]; wants = {"auto": "true 4", "always": "true 0", "off": "off"}
    print("-- the keyboard alone, nothing chosen yet", flush=True); store(3); start(); was = free_mb()     # (others may fill the disk meanwhile)
    ok(settings(), "Ctrl+comma opens it"); time.sleep(1); w = words(); ok(chosen() == default, f"the compiler is what nothing chosen means: {chosen()}"); auto_mb = int(amount().split()[0]); ok(one("GtkCheckButton", "Automatic")["value"] == 1 and 64 <= auto_mb <= 256, f"the space is automatic: {amount()}")
    m = re.search(r"3 MB in use, ([\d.]+) (GB|MB) free on the disk", w); free = float(m[1]) * (1024 if m[2] == "GB" else 1) if m else 0; now = free_mb(); ok(min(was, now) - 120 < free < max(was, now) + 120, f"in use and free: {m and m[0]}"); ok(not os.path.exists(INI), "opening it wrote nothing"); print("      " + w)
    ok(next(c for c in controls()[1] if c["focus"])["text"] == chosen(), "the keyboard is on the choice")
    for k in {"Off": "Up Down Up Down", "Automatic": "Down Up Down Up"}[default].split():      # (both, whatever the default is)
        was = chosen(); key(k); now = chosen(); ok(now != was and setting("compiler") == WORD[now], f"{k}: {was} -> {now}, compiler={setting('compiler')}"); p = new_page(); ok(p["compiler"] == wants[WORD[now]], f"a page opened now has: {p['compiler']}")
    ok(setting("scripts-mb") is None, "the space is still untouched"); key("Tab"); ok(one("GtkCheckButton", "Automatic")["focus"], "Tab goes on to Automatic")
    key("space"); near = min(STEPS, key=lambda s: abs(s - auto_mb)); ok(setting("scripts-mb") == str(near) and not one("GtkCheckButton", "Automatic")["value"], f"switched off: the step nearest to {auto_mb} MB, scripts-mb={setting('scripts-mb')}")
    key("Tab"); key("End"); time.sleep(.8); ok(setting("scripts-mb") == "4096", f"Tab, End: scripts-mb={setting('scripts-mb')}"); quarter = (free_mb() + 3) / 4; ok(("a quarter of the free disk" in words()) == (quarter < 4096), f"a quarter of what's free is {quarter:.0f} MB, and the window {'says so' if quarter < 4096 else 'says nothing'}"); print("      " + words())
    for s in STEPS[-2::-1]:
        key("Left"); time.sleep(.8); ok(setting("scripts-mb") == str(s) and amount() == (f"{s // 1024} GB" if s > 512 else f"{s} MB" if s else "None"), f"Left: scripts-mb={setting('scripts-mb')}, shown as {amount()}")
        if s in (512, 0): p = new_page(); ok((p["mb"], p["store"]) == ((str(s), STORE) if s else (None, None)), f"a page opened now has: {p['mb']} MB, {p['store']}")
    ok(until(lambda: not glob.glob(STORE + "/*/*.jsbc") and "0 MB in use" in words()), "None: the store is empty, and the window says so"); key("Right"); key("Right"); key("shift+Tab"); key("space"); time.sleep(.5); ok(setting("scripts-mb") is None and one("GtkCheckButton", "Automatic")["value"] == 1, "Automatic again: scripts-mb is gone from the file")
    p = new_page(); ok(p["store"] == STORE and 64 <= int(p["mb"] or 0) <= 256, f"a page opened now has: {p['mb']} MB")
    key("Tab"); x("key", "Home", "Escape"); ok(until(lambda: not is_open(), 5), "Escape closes it"); ok(setting("scripts-mb") == "0", f"and what was chosen just before is written: scripts-mb={setting('scripts-mb')}"); ok(until(lambda: controls()[0]["gone"] == 1, 5), "the window's memory is given back")
    ok(settings() and WORD[chosen()] == setting("compiler"), "opened again it shows what's in the file"); n = len(pages()); key("ctrl+w"); ok(until(lambda: not is_open(), 5) and len(pages()) == n, "Ctrl+W closes it, not a tab"); end()

    print("-- the mouse", flush=True); start("[engine]\n# mine\njit=true\n"); click(max((c for c in controls()[1] if c["kind"] == "GtkMenuButton"), key=lambda c: c["x"])); time.sleep(.6); click(one("GtkMenuItem", "Settings…")); ok(until(is_open, 5), "Settings… in the menu opens it"); time.sleep(.8)
    for n in ("Automatic", "Off", "Automatic"): click(one("GtkRadioButton", n), 40); ok(setting("compiler") == WORD[n] and chosen() == n, f"{n}: compiler={setting('compiler')}")
    click(one("GtkCheckButton", "Automatic"), 40); ok(setting("scripts-mb") is not None, f"Automatic off: scripts-mb={setting('scripts-mb')}"); s = one("GtkScale"); at = int(s["value"]); px = lambda i: round(s["x"] + 9 + (s["w"] - 18) / 7 * i); y = s["y"] + s["h"] // 2
    x("mousemove", px(at), y); x("mousedown", 1); [(x("mousemove", px(at) + round((px(6) - px(at)) * i / 8), y), time.sleep(.05)) for i in range(1, 9)]; time.sleep(.2); x("mouseup", 1); time.sleep(1); ok(setting("scripts-mb") == "2048", f"the slider drawn to 2 GB: scripts-mb={setting('scripts-mb')}")
    click(one("GtkCheckButton", "Automatic"), 40); ok(setting("scripts-mb") is None, "Automatic again")
    s = one("GtkScale"); r = one("GtkRadioButton", "Off"); x("mousemove", px(1), y, "click", 1, "mousemove", r["x"] + 40, r["y"] + r["h"] // 2, "click", 1); time.sleep(1.2); ok(setting("scripts-mb") not in (None, "256") and setting("compiler") == "off", f"the slider, and something else at once: scripts-mb={setting('scripts-mb')}, compiler={setting('compiler')}")
    ok("# mine" in open(INI).read() and setting("jit") == "true", "what else was in the file is still there"); n = pages(); key("Escape"); key("F5"); time.sleep(3); ok(pages() == n, "a page that's open keeps its process, and what it had, when it's loaded again"); end()

    print("-- a page that's open, and what's opened from it after another choice", flush=True); server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Links); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start()
    for what, row, press, new in (("a link in the same tab, the same site", 0, (), False), ("a link in the same tab, another site", 1, (), False), ("the same with Ctrl held: a new tab", 1, ("ctrl",), True), ("a middle click: a new tab", 0, (2,), True), ("a link that opens a tab itself", 2, (), None)):
        start("[engine]\ncompiler=off\n"); subprocess.run([T + "/g4-browser", f"http://localhost:{server.server_port}/start"], env=env, timeout=60, capture_output=True); until(lambda: "start" in Links.asked); time.sleep(4)
        settings(); click(one("GtkRadioButton", "Automatic"), 40); key("Escape"); time.sleep(.5); Links.asked.clear(); v = one("WebKitWebView"); was = worked(); x("mousemove", v["x"] + 60, v["y"] + 50 * row + 25); time.sleep(.2)
        if press == ("ctrl",): x("keydown", "ctrl", "click", 1, "keyup", "ctrl")
        else: x("click", *(press or (1,)))
        until(lambda: Links.asked, 15); time.sleep(6); now = worked(); did = {p: now[p] - was.get(p, 0) for p in now}; p = max(did, key=did.get); got = f"{what}: {'a new process' if p not in was else 'the process there was'}, {has(p)}"
        if new is None: print("      " + got, flush=True)      # (the window says "may": the engine decides)
        else: ok(Links.asked[:1] == [("same", "other")[row]] and (p not in was, has(p)) == (new, "true 4" if new else "off"), got)
        end()

    print("-- \"always\", written into the file by hand", flush=True); start("[engine]\ncompiler=always\n"); settings(); ok(chosen() == "Automatic" and not any(c["text"] == "Always" for c in controls()[1]), "the window shows Automatic and doesn't offer Always"); ok(setting("compiler") == "always", "opening it wrote nothing"); key("Escape"); p = new_page(); ok(p["compiler"] == "true 0", f"a page has: {p['compiler']}"); end()
    print("-- the menu's JIT off", flush=True); start("[engine]\njit=false\ncompiler=auto\n"); settings(); ok("Fast JavaScript engine (JIT): Off" in words() and not any(c["can"] for c in controls()[1] if c["kind"] == "GtkRadioButton" and c["text"] in WORD), "it says so, and the compiler is grey"); end()
    print("-- two processors", flush=True); start("[engine]\ncompiler=auto\n", 2); settings(); r = {c["text"]: c for c in controls()[1] if c["kind"] == "GtkRadioButton"}; ok("processors" not in words() and r["Automatic"]["can"] and chosen() == "Automatic", "all is as with one")
    p = new_page(); ok(p["compiler"] == "true 4", "a page has: " + p["compiler"]); click(r["Off"], 40); ok(setting("compiler") == "off", "Off can be chosen"); p = new_page(); ok(p["compiler"] == "off", "and a page has: " + p["compiler"]); end()
    print("-- a crash with the compiler on, and a second one", flush=True); start("[engine]\ncompiler=auto\n"); settings(); ok("stopped working" not in words(), "nothing said before"); os.kill(pages()[-1], signal.SIGABRT); ok(until(lambda: "until you open the Browser again" in words(), 30), "the open window says that it's off until the Browser is opened again"); print("      " + words()); ok(chosen() == "Automatic", "the choice stays"); end()
    again(); settings(); ok("stopped working" not in words(), "the Browser opened again: nothing said"); os.kill(pages()[-1], signal.SIGABRT); ok(until(lambda: "until the next update" in words(), 30), "the second: off until the next engine"); end()
    again(); settings(); ok("until the next update" in words() and chosen() == "Automatic", "the Browser opened again: it still says so"); key("Down"); ok(setting("compiler") == "off" and "stopped working" not in words(), "with Off chosen there's nothing to say"); end()
finally:
    for p in (browser, wm):
        if p and p.poll() is None: p.kill()
    for p in pages(): os.kill(p, signal.SIGKILL)
    if (bad or sys.exc_info()[0] not in (None, SystemExit)) and os.path.exists(T + "/log"): print(open(T + "/log", errors="replace").read()[-1500:])
    shutil.rmtree(T, ignore_errors=True)
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
