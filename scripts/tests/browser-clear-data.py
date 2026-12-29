#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The Browser's "Clear cookies and website data…" (browser/sitedata.h): Cancel changes nothing, "Only kauri.nz" makes that site forget its visitor (also the part of it under another name),
"All Websites" the others too; the history stays. Two sites of our own, the real Browser on a virtual screen, its menu and the question used with the mouse. Run by itself:

  scripts/tests/isolate.sh python3 scripts/tests/browser-clear-data.py [TREE]     (two names in its own /etc/hosts; the forge VM, with its WebKitGTK)
"""
import http.server, json, os, shlex, shutil, signal, subprocess, sys, tempfile, threading, time
if "CLEAR_DATA_TEST" not in os.environ:
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, *sys.argv], env=dict(os.environ, CLEAR_DATA_TEST="1")).returncode)
ROOT = os.path.realpath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); T = tempfile.mkdtemp(prefix="clear-data-", dir="/var/tmp"); H = T + "/home"; WHERE = T + "/where"; bad = 0

SPY = r"""#define main browser_main
#include "g4-browser.c"
#undef main
static void tell(GtkWidget *w, gpointer f)
{
	GtkAllocation a; int x = 0, y = 0; const char *t = GTK_IS_MENU_ITEM(w) ? gtk_menu_item_get_label(GTK_MENU_ITEM(w)) : GTK_IS_BUTTON(w) ? gtk_button_get_label(GTK_BUTTON(w)) : NULL;
	if (!gtk_widget_get_window(w) || !gtk_widget_get_mapped(w)) return;
	gtk_widget_get_allocation(w, &a); gdk_window_get_origin(gtk_widget_get_window(w), &x, &y);
	if (GTK_IS_MENU_BUTTON(w) || GTK_IS_MENU_ITEM(w) || GTK_IS_BUTTON(w)) fprintf(f, "%s\t%d\t%d\n", GTK_IS_MENU_BUTTON(w) ? "(menu)" : t ? t : "", x + a.x + a.width / 2, y + a.y + a.height / 2);
	if (GTK_IS_CONTAINER(w) && !GTK_IS_MENU_ITEM(w)) gtk_container_forall(GTK_CONTAINER(w), tell, f);
}
static gboolean asked(gpointer u)
{
	FILE *f = fopen(WHERE ".new", "w");
	for (GList *l = gtk_window_list_toplevels(); l; l = l->next) if (GTK_IS_BIN(l->data) && gtk_widget_get_mapped(l->data) && gtk_bin_get_child(l->data)) tell(gtk_bin_get_child(l->data), f);
	fclose(f); g_rename(WHERE ".new", WHERE); return TRUE;
}
int main(int argc, char **argv) { g_unix_signal_add(SIGUSR2, asked, NULL); return browser_main(argc, argv); }
"""


def ok(good, what):
    global bad
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good


def until(what, seconds=20):
    end = time.time() + seconds
    while time.time() < end:
        if what(): return True
        time.sleep(.1)
    return False


class Sites(http.server.BaseHTTPRequestHandler):     # /in leaves something in every place a site has; / says in the title what is still there
    def do_GET(s):
        cookies = s.headers.get("Cookie", ""); s.send_response(200); s.send_header("Content-Type", "text/html; charset=utf-8"); s.send_header("Cache-Control", "no-store")
        if s.path == "/in": s.send_header("Set-Cookie", "visitor=7; Max-Age=86400; HttpOnly"); s.send_header("Set-Cookie", "now=1")
        s.end_headers(); s.wfile.write(("""<!doctype html><title>…</title><script>
const sent = %s, name = location.hostname; if (location.pathname == "/in") { localStorage.a = 1; sessionStorage.a = 1; }
const open = indexedDB.open("kept", 1); open.onupgradeneeded = e => { if (location.pathname != "/in") e.target.transaction.abort(); else open.result.createObjectStore("a"); };
const say = db => { document.title = (location.pathname == "/in" ? "in " : "see ") + name + ": " + [sent.includes("visitor=7") && "cookie", sent.includes("now=1") && "session", localStorage.a && "store", db && "database"].filter(x => x).join(" ") + "."; };
open.onsuccess = () => { open.result.close(); say(true); }; open.onerror = () => say(false);</script>""" % json.dumps(cookies)).encode())

    def log_message(s, *a): pass


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()
def titles(): return [x("getwindowname", w) for w in x("search", "--onlyvisible", "--class", "g4-browser").split()]


def where():
    if os.path.exists(WHERE): os.unlink(WHERE)
    os.kill(browser.pid, signal.SIGUSR2); until(lambda: os.path.exists(WHERE)); return {l.split("\t")[0]: l.split("\t")[1:] for l in open(WHERE).read().splitlines()}


def click(what):
    if browser.poll() is not None: sys.exit("the Browser has gone: " + open(T + "/log").read()[-400:])
    until(lambda: what in where(), 10); at = where().get(what)
    if not at: ok(False, f"{what} is there to click: {list(where())}"); return
    time.sleep(.3); x("mousemove", *at); time.sleep(.2); x("click", 1); time.sleep(.6)


def go(address):     # what the page says once it has looked
    kind = "in " if address.endswith("/in") else "see "; name = address.split("/")[0]
    x("key", "ctrl+l"); time.sleep(.2); x("type", "--delay", 15, f"http://{name}:{PORT}/{address.split('/', 1)[1]}"); x("key", "Return"); time.sleep(.8)
    until(lambda: any(t.startswith(f"{kind}{name}: ") for t in titles())); return next((t.split(": ")[1].split(".")[0] for t in titles() if t.startswith(f"{kind}{name}: ")), None)


def clear(button): click("(menu)"); click("Clear cookies and website data…"); names = [n for n in where() if n in ("Cancel", "All Websites") or n.startswith("Only ")]; click(button); time.sleep(1.5); return names


browser = None
try:
    os.makedirs(H); names = "www.kauri.nz forum.kauri.nz tui.org.nz"
    subprocess.run(["sudo", "-n", "sh", "-c", f"echo 127.0.0.1 {names} >> /etc/hosts; ip addr add 10.9.9.9/32 dev lo"], check=True)     # (with 127.0.0.1 alone, names aren't even looked up)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Sites); PORT = server.server_port; threading.Thread(target=server.serve_forever, daemon=True).start()
    open(T + "/spy.c", "w").write(f'#define WHERE "{WHERE}"\n' + SPY); flags = subprocess.run("pkg-config --cflags --libs webkit2gtk-4.1 gtk+-3.0 libsoup-3.0 libxml-2.0", shell=True, capture_output=True, text=True).stdout
    made = subprocess.run(["gcc", "-O1", "-std=gnu11", "-w", f'-DFILTERS="{T}/none"', f"-I{ROOT}/browser", "-o", T + "/g4-browser", T + "/spy.c", ROOT + "/browser/reader.c", *shlex.split(flags), "-lm"], capture_output=True, text=True)
    if made.returncode: sys.exit(made.stderr[-1500:])
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")} | {"HOME": H, "NO_AT_BRIDGE": "1", "GIO_USE_VFS": "local", "WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS": "1"}
    browser = subprocess.Popen([T + "/g4-browser", f"http://www.kauri.nz:{PORT}/in"], env=env, stdout=open(T + "/log", "w"), stderr=subprocess.STDOUT)
    until(lambda: any("www.kauri.nz" in t for t in titles()), 60); time.sleep(1); ALL = "cookie session store database"
    for a in ("forum.kauri.nz/in", "tui.org.nz/in"): go(a)
    r = [go(a) for a in ("www.kauri.nz/", "forum.kauri.nz/", "tui.org.nz/")]; ok(r == [ALL] * 3, f"three addresses of two sites know their visitor again: {r}")
    ok((n := clear("Cancel"))[0:] and sorted(n) == ["All Websites", "Cancel", "Only tui.org.nz"], f"the question's buttons: {n}")
    ok([go(a) for a in ("tui.org.nz/", "www.kauri.nz/")] == [ALL] * 2, "Cancel changes nothing"); clear("Only kauri.nz"); r = [go(a) for a in ("www.kauri.nz/", "forum.kauri.nz/", "tui.org.nz/")]
    ok(r[0] == r[1] == "", f"Only kauri.nz: both of its addresses have forgotten: {r[:2]}"); ok(r[2] == ALL, f"   and the other site hasn't: {r[2]}")
    go("www.kauri.nz/in"); clear("All Websites"); r = [go(a) for a in ("www.kauri.nz/", "tui.org.nz/")]; ok(r == ["", ""], f"All Websites: nobody knows the visitor: {r}")
    history = open(H + "/.local/share/g4-browser/history.tsv").read(); ok("tui.org.nz" in history and "www.kauri.nz" in history, "the history is still there"); ok(browser.poll() is None, "the Browser goes on")
finally:
    if browser: browser.terminate()
    if bad: print(open(T + "/log").read()[-600:])
    if os.environ.get("G4_KEEP"): print("kept:", T)
    else: shutil.rmtree(T, ignore_errors=True)
print("== " + ("passed" if not bad else f"{bad} failed")); sys.exit(bool(bad))
