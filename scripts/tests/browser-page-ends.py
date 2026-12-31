#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A page's process that ends by itself leaves a note of where in the engine it was (browser/lastwords.h, pageends.h): the real Browser on a virtual screen, whose page's
process is really ended, from outside and by faults in a small library that's loaded into it; WebKit's sandbox is on. The note names the right function, has nothing of
the page in it, and the page is opened again as it always was. About two minutes.

  browser-page-ends.py            on Linux with WebKitGTK, Xvfb, bubblewrap and a compiler
  browser-page-ends.py without    the page's process has no handlers: has to fail
"""
import bisect, http.server, os, re, shlex, shutil, signal, subprocess, sys, tempfile, threading, time
sys.dont_write_bytecode = True
if "PAGE_ENDS" not in os.environ:
    sys.exit(subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", "--", "taskset", "-c", str(max(os.sched_getaffinity(0))), sys.executable, *sys.argv], env=dict(os.environ, PAGE_ENDS="1")).returncode)      # (one processor: the compiler is for those)
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")); T = tempfile.mkdtemp(prefix=".page-ends-", dir=os.path.expanduser("~")); H = T + "/home"; DO = T + "/do"
KEPT = H + "/.local/share/g4-browser/page-ends.txt"; bad = looked = 0; browser = None; asked = []

# The page's part and the Browser, each with a way for the test to say what's to be done
PART = r"""#include "page-part.c"
#include <dlfcn.h>
static gboolean on_test(WebKitWebPage *p, WebKitUserMessage *m, gpointer u)
{
	if (strcmp(webkit_user_message_get_name(m), "test-end")) return FALSE;
	void *l = dlopen(PAGE_PART "/libends.so", RTLD_NOW); void (*f)(const char *) = l ? dlsym(l, "ends_outer") : NULL;
	if (f) f(g_variant_get_string(webkit_user_message_get_parameters(m), NULL));
	return TRUE;
}
static void on_test_page(WebKitWebExtension *e, WebKitWebPage *p, gpointer u) { g_signal_connect(p, "user-message-received", G_CALLBACK(on_test), NULL); }
G_MODULE_EXPORT void webkit_web_extension_initialize_with_user_data(WebKitWebExtension *e, GVariant *v) { webkit_web_extension_initialize(e); g_signal_connect(e, "page-created", G_CALLBACK(on_test_page), NULL); }
"""
SPY = r"""#include <gtk/gtk.h>
#include <errno.h>
#include <stdio.h>
#include <sys/ioctl.h>
/* What Linux says from 6.15 on about a process that has ended, by its pidfd; an older one here doesn't know the question. */
static int spy_ioctl(int fd, unsigned long what, unsigned long long *info) { int s; FILE *f = fopen(DO ".status", "r"); if (what != 0xC040FF0B || info[0] != 8 || !f || fscanf(f, "%d", &s) != 1) { errno = ENOTTY; if (f) fclose(f); return -1; } fclose(f); info[0] = 1 | 4 | 8; ((int *)info)[15] = s; return 0; }
#define ioctl(fd, what, info) spy_ioctl(fd, what, (void *)(info))
#define main browser_main
#include "g4-browser.c"
#undef main
static gboolean told(gpointer u)
{
	g_autofree char *all = NULL; if (!g_file_get_contents(DO, &all, NULL, NULL)) return TRUE;
	g_auto(GStrv) w = g_strsplit(g_strstrip(all), " ", 2); Browser *b = g_object_get_data(views->data, "browser");
	if (!strcmp(w[0], "tab")) new_tab(b, w[1], NULL, TRUE);
	else if (!strcmp(w[0], "end")) webkit_web_view_send_message_to_page(current_view(b), webkit_user_message_new("test-end", g_variant_new_string(w[1])), NULL, NULL, NULL);
	g_unlink(DO); return TRUE;
}
int main(int argc, char **argv) { g_timeout_add(100, told, NULL); return browser_main(argc, argv); }
"""


def ok(good, what, more=""):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1
    if not good and more: print(more, flush=True)


def until(what, seconds=20):
    end = time.time() + seconds
    while time.time() < end:
        if what(): return True
        time.sleep(.1)
    return False


class Site(http.server.BaseHTTPRequestHandler):
    def do_GET(s):
        asked.append(s.path); body = b"<!DOCTYPE html><title>Sekret title</title><p>sekret words"; s.send_response(200); s.send_header("Content-Type", "text/html"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)
    def log_message(s, *a): pass


def pages():     # this test's pages' processes, oldest first
    out = []
    for p in filter(str.isdigit, os.listdir("/proc")):
        try:
            if open(f"/proc/{p}/comm").read().strip() == "WebKitWebProces" and f"HOME={H}\0" in open(f"/proc/{p}/environ").read(): out.append((int(open(f"/proc/{p}/stat").read().rsplit(")", 1)[1].split()[19]), int(p)))
        except OSError: pass
    return [p for _, p in sorted(out)]


def do(what): until(lambda: not os.path.exists(DO)); open(DO + ".new", "w").write(what); os.rename(DO + ".new", DO); until(lambda: not os.path.exists(DO))
def notes(): return [n for n in re.split(r"(?m)^(?=== )", open(KEPT).read()) if n] if os.path.exists(KEPT) else []
def words(n): return dict(l.split(": ", 1) for l in n.splitlines() if ": " in l)


def names():
    run = lambda *a: subprocess.run(a, capture_output=True, text=True).stdout.splitlines(); lib = T + "/part/libends.so"
    table = sorted((int(w[0], 16), w[2]) for w in map(str.split, run("nm", "-n", lib)) if len(w) == 3 and w[1] in "tT"); parts = [(int(p[1], 16), int(p[2], 16), int(p[4], 16)) for p in map(str.split, run("readelf", "-lW", lib)) if p and p[0] == "LOAD"]
    def name(place):
        m = re.fullmatch(r"libends\.so\+([0-9a-f]+)", place)
        if not m: return place.split("+")[0]
        at = next(int(m[1], 16) - o + v for o, v, n in parts if o <= int(m[1], 16) < o + n); return table[bisect.bisect_right(table, (at, "~")) - 1][1].split(".")[0]
    return name


def end(how, compiled=False):     # a page in a new tab, ended so; its note, and how often its page was asked for
    path = f"/sekret-address-{len(asked)}?sekret=1"; old = pages(); do("tab " + SITE + path); until(lambda: path in asked and set(pages()) - set(old)); time.sleep(1.5); new = [p for p in pages() if p not in old]
    before = len(notes()); last = notes()[-1:]
    if isinstance(how, int): os.kill(new[-1], how)
    else: do("end " + how)
    until(lambda: notes()[-1:] != last, 10); time.sleep(2); return (notes() or ["nothing\n"])[-1] if notes()[-1:] != last else "nothing\n", asked.count(path), new[-1]


def checks():
    name = names(); p = pages(); caught = int(re.search(r"SigCgt:\s*(\w+)", open(f"/proc/{p[-1]}/status").read())[1], 16)
    parent = int(open(f"/proc/{p[-1]}/stat").read().rsplit(")", 1)[1].split()[1]); ok(open(f"/proc/{parent}/comm").read().strip() == "bwrap", "the page's process is in its sandbox")
    ok(all(caught >> (s - 1) & 1 for s in (4, 5, 6, 7, 8, 11)), f"and has its handlers: SigCgt {caught:x}"); ok(not notes(), "nothing is noted so far")
    n, times, pid = end(signal.SIGABRT); w = words(n); print("\n".join("      " + l for l in n.splitlines()[:9])); ok(w.get("signal") == "6 ABRT, code 0, main thread" and w.get("engine", "").endswith("compiler on") and w.get("window") == "WebKit says crashed", "SIGABRT, sent from outside, with the compiler on", n)
    ok(times == 2, "and the page is opened again, once"); ok(re.search(r"after: \d+ s, [1-9]\d+ MB", n), "how long, and how much memory: " + w.get("after", "-"))
    for s in (signal.SIGSEGV, signal.SIGILL, signal.SIGBUS, signal.SIGFPE, signal.SIGTRAP): n, times, _ = end(s); w = words(n); ok(w.get("signal", "").startswith(f"{int(s)} ") and w["engine"].endswith("compiler off") and times == 1, f"{s.name}, sent from outside, the compiler rests: {w.get('signal')}", n)
    for how, sig, nip, first in (("null", "11", "(near nothing)", "ends_middle"), ("text", "11", None, "ends_middle"), ("abort", "6", "libc.so.6", "ends_middle"), ("ill", "4", "ends_ill", None), ("made", "4", "(compiled code)", "ends_middle")):
        n, _, _ = end(how); w = words(n); f = [name(l.split(" ", 1)[1]) for l in n.splitlines() if l[0] == "#"]; ok(w.get("signal", "").startswith(sig + " ") and nip in (None, name(w.get("nip", ""))) and "ends_outer" in f and (not first or f[0] == first), f"{how}: {w.get('signal')}, nip {name(w.get('nip', '-'))}; {' < '.join(f[:6])}", n)
    n, _, _ = end("thread"); w = words(n); ok(w.get("signal", "").endswith("thread a helper"), f"another thread: {w.get('signal')}", n)
    n, _, _ = end("exit"); ok("\nexit: 3\n" in n and "signal:" not in n, "exit(), called by a library: " + " < ".join(name(l.split(" ", 1)[1]) for l in n.splitlines() if l[0] == "#")[:80], n)
    n, _, _ = end("exit-now"); ok("kernel: not known" in n and n.endswith("page: no last word\n"), "_exit(), and the kernel can't tell: " + " / ".join(n.splitlines()[-2:]), n)
    open(DO + ".status", "w").write(str(4 << 8)); n, _, _ = end("exit-now"); ok("kernel: it ended itself, with 4\npage: no last word\n" in n, "_exit(), and it can (a stand-in's answer): " + " / ".join(n.splitlines()[-2:]), n)
    open(DO + ".status", "w").write("9"); n, _, _ = end(signal.SIGKILL); ok("kernel: ended by signal 9\npage: no last word, so it came from outside" in n, "SIGKILL (likewise): " + " / ".join(n.splitlines()[-2:]), n); os.unlink(DO + ".status")
    k = len(notes()); first = notes()[0]
    for i in range(21 - k): end(signal.SIGILL)
    whole = open(KEPT).read(); ok(len(notes()) == 20 and notes()[0] != first, f"the last 20 are kept ({len(notes())})"); ok(len(whole) <= 65536 and os.stat(KEPT).st_mode & 0o777 == 0o600, f"{len(whole)} bytes, for the person alone: {os.stat(KEPT).st_mode & 0o777:o}")
    ok(not re.search(r"(?i)sekret|title|http|127\.0|" + re.escape(os.environ.get("USER", "nobody at all")) + "|/home", whole), "nothing of the page, and no folder"); ok(whole.isascii() and not re.search(r"\b0x|[0-9a-f]{8}", re.sub(r"\+[0-9a-f]+", "", whole)), "and no bare address")
    log = open(T + "/log", errors="replace").read(); ok("CRITICAL" not in log and "no sandbox" not in log, "without a complaint", "\n".join(l for l in log.splitlines() if "CRITICAL" in l or "no sandbox" in l)[:600])


try:
    os.makedirs(H + "/.cache"); os.makedirs(H + "/.config"); os.makedirs(T + "/part"); open(T + "/spy.c", "w").write(SPY); open(T + "/part.c", "w").write("#define _GNU_SOURCE\n" + PART)
    flags = lambda p: shlex.split(subprocess.run("pkg-config --cflags --libs " + p, shell=True, capture_output=True, text=True).stdout)
    if sys.argv[1:] == ["without"]: s = open(ROOT + "/browser/page-part.c").read(); assert "last_words_start()" in s; open(T + "/part.c", "w").write(PART.replace('#include "page-part.c"', s.replace("int words = last_words_start();", "int words = -1;")))
    subprocess.run(["cc", "-O1", "-w", "-shared", "-fPIC", f'-DPAGE_PART="{T}/part"', "-I", ROOT + "/browser", "-o", T + "/part/g4-page.so", T + "/part.c", *flags("webkit2gtk-web-extension-4.1")], check=True)
    subprocess.run(["cc", "-O1", "-Wall", "-fno-omit-frame-pointer", "-shared", "-fPIC", "-o", T + "/part/libends.so", ROOT + "/scripts/tests/browser-page-ends.c"], check=True)
    subprocess.run(["cc", "-O1", "-std=gnu11", "-D_GNU_SOURCE", "-w", f'-DDO="{DO}"', f'-DFILTERS="{T}/none"', f'-DPAGE_PART="{T}/part"', "-DENDS_WAIT=300", "-I", ROOT + "/browser", "-o", T + "/g4-browser", T + "/spy.c", ROOT + "/browser/reader.c", *flags("webkit2gtk-4.1 libxml-2.0 libsoup-3.0"), "-lm"], check=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}; env.update(HOME=H, NO_AT_BRIDGE="1", GSETTINGS_BACKEND="memory", G_MESSAGES_DEBUG="all", LC_ALL="C.UTF-8", JSC_useWasmFaultSignalHandler="false", JSC_usePollingTraps="true")      # (on a G4 the engine has no handlers of its own)
    http.server.ThreadingHTTPServer.daemon_threads = True; server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site); SITE = f"http://127.0.0.1:{server.server_port}"; threading.Thread(target=server.serve_forever, daemon=True).start()
    browser = subprocess.Popen([T + "/g4-browser", SITE + "/start"], env=env, stdout=open(T + "/log", "a"), stderr=subprocess.STDOUT); until(lambda: "/start" in asked, 60); time.sleep(3)
    checks()
finally:
    if browser and browser.poll() is None: browser.kill()
    for p in pages():
        try: os.kill(p, signal.SIGKILL)
        except ProcessLookupError: pass      # (it has ended by itself meanwhile)
    if sys.exc_info()[0] not in (None, SystemExit) and os.path.exists(T + "/log"): print(open(T + "/log", errors="replace").read()[-2500:])
    shutil.rmtree(T, ignore_errors=True)
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
