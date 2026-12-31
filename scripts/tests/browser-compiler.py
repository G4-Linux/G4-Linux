#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""JavaScript's compiler in the Browser (browser/compiler.h): what the pages' processes are started with, and the way back when one crashes. The rules alone first; then the real
Browser on a virtual screen, whose page's process is really ended: by SIGABRT, as a failed check in the engine does it (a SIGSEGV from outside is swallowed: JavaScriptCore has a
handler that waits for the fault to come again), and by the kernel for want of memory.

  browser-compiler.py     on Linux with WebKitGTK, Xvfb, xwininfo and a compiler; the memory needs sudo and systemd-run; browser/ is taken from beside this folder
"""
import os, re, shlex, shutil, signal, subprocess, sys, tempfile, time
if not os.environ.get("COMPILER_TEST"): os.environ["COMPILER_TEST"] = "1"; os.execvp("xvfb-run", ["xvfb-run", "-a", "-s", "-screen 0 800x600x24", sys.executable, *sys.argv])
src = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../browser")); T = tempfile.mkdtemp(prefix="compiler-"); bad = 0; left = False; browser = None
INI = T + "/home/.config/g4-browser/settings.ini"; MODES = {"auto": "true 4 4 2000", "always": "true 0 500"}

RULES = r"""#define _GNU_SOURCE
#include "one.h"
static int bad, done; static char *path;
static void is(const char *what, int got, int want) { done++; if (got != want) { bad++; printf("BAD: %s: %d, not %d\n", what, got, want); } }
static void start(void) { memset(&compiler, 0, sizeof compiler); compiler_apply(path, TRUE); }   /* the Browser is opened again */
static char *key(const char *k) { g_autoptr(GKeyFile) f = g_key_file_new(); g_key_file_load_from_file(f, path, 0, NULL); return g_key_file_get_string(f, "engine", k, NULL); }
static int env(const char *k, const char *want) { return g_strcmp0(g_getenv(k), want) == 0; }
#define put(k, v) compiler_note(path, k, v)
int main(int argc, char **argv)
{
	path = argv[1]; gint64 t = 1800000000, day = 24 * 3600; int one = argc < 3;
	is("an engine's name", strcmp(compiler_engine((void *)g_malloc), "unknown") != 0, 1);
	if (!one) { start(); is("two processors", compiler.on, 0); put("compiler", "always"); start(); is("always, two processors", compiler.on, 0); g_setenv("G4_BROWSER_COMPILER", "always", 1); start(); is("asked for by hand", compiler.on, 1); goto end; }
	start(); is("nothing chosen", compiler.on, COMPILER_DEFAULT != COMPILER_OFF);
	put("compiler", "auto"); start(); is("chosen by hand: auto", env("WEBKIT_COMPILER_SHARE_KB", "4") && env("WEBKIT_COMPILER_TIMES", "4") && env("JSC_thresholdForJITAfterWarmUp", "2000") && env("JSC_useBaselineJIT", "true"), 1);
	compiler_apply(path, FALSE); is("no machine code at all", compiler.on || g_getenv("JSC_useBaselineJIT") || g_getenv("WEBKIT_COMPILER_SHARE_KB") || g_getenv("WEBKIT_COMPILER_TIMES") || g_getenv("JSC_thresholdForJITAfterWarmUp"), 0);
	for (int i = 0; i < 2; i++) {
		const char *mine = i ? "always" : "auto"; put("compiler", mine); put("compiler-off", NULL); put("compiler-crash", NULL);
		start(); is(mine, compiler.on && env("WEBKIT_COMPILER_SHARE_KB", i ? "0" : "4") && env("WEBKIT_COMPILER_TIMES", i ? NULL : "4"), 1);
		is("the first", compiler_crashed(path, t, t), COMPILER_RESTS); is("a tab of the same process", compiler_crashed(path, t + 3, t + 3), COMPILER_RESTS); is("and one while the clock is set back", compiler_crashed(path, t - day, t + 4), COMPILER_RESTS); compiler_apply(path, TRUE); is("it rests", compiler.on || g_getenv("JSC_useBaselineJIT"), 0);
		start(); is("the Browser opened again", compiler.on, 1); is("the second", compiler_crashed(path, t + 3 * day, t + 3 * day), COMPILER_STAYS_OFF); is("a tab of the same process, the second", compiler_crashed(path, t + 3 * day + 5, t + 3 * day + 5), COMPILER_STAYS_OFF);
		start(); is("opened again after the second", compiler.on, 0); { g_autofree char *c = key("compiler"); is("the choice stays", !strcmp(c, mine), 1); }
		put("compiler-off", "1-2"); start(); is("another engine", compiler.on, 1);
		put("compiler-off", NULL); put("compiler-crash", NULL); start(); compiler_crashed(path, t, t); start(); is("eight days later it's the first again", compiler_crashed(path, t + 8 * day, t + 8 * day), COMPILER_RESTS);
		put("compiler-crash", "1800000000 1-2"); start(); is("another engine's crash", compiler_crashed(path, t + day, t + day), COMPILER_RESTS);
		put("compiler-crash", NULL); start(); compiler_crashed(path, t, t); compiler_cleared(path); compiler_apply(path, TRUE); { g_autofree char *c = key("compiler-crash"); is("taken back", compiler.on && !c, 1); }
		start(); compiler_crashed(path, t, t); start(); compiler_crashed(path, t + day, t + day); compiler_cleared(path); start(); { g_autofree char *c = key("compiler-crash"); is("the second taken back, the first stays", compiler.on && c, 1); }
		put("compiler-crash", NULL); start(); is("nothing to acquit", compiler_acquitted(path), 0); compiler_crashed(path, t, t); is("nor one that nobody counted", compiler_acquitted(path), 0); compiler.counted = 1; is("ended from outside", compiler_acquitted(path) && !compiler.rests, 1); { g_autofree char *c = key("compiler-crash"); is("and nothing is noted", !c, 1); }
		start(); compiler_crashed(path, t, t); compiler.counted = 2; is("two ended, one of them from outside", compiler_acquitted(path) || !compiler.rests, 0); { g_autofree char *c = key("compiler-crash"); is("the other still counts", c != NULL, 1); }
		put("compiler-crash", "rubbish"); start(); is("rubbish in the file", compiler_crashed(path, t, t), COMPILER_RESTS); put("compiler-crash", "1900000000 x"); start(); is("the clock set back", compiler_crashed(path, t, t), COMPILER_RESTS);
	}
	put("compiler", "off"); start(); is("off", compiler.on, 0);
end:	printf("%s: the rules%s: %d checks, %d wrong\n", bad ? "BAD" : "ok", one ? "" : ", two processors", done, bad); return bad != 0;
}
"""


# What Linux says from 6.15 on about a process that has ended, by its pidfd (browser/pageends.h): an older one doesn't know the question
ENDS = r"""#include <sys/ioctl.h>
#include <errno.h>
#include <stdio.h>
static __attribute__((unused)) int told_ioctl(int fd, unsigned long what, unsigned long long *info) { int s, n; FILE *f = fopen(STATUS, "r"); (void)fd; n = f ? fscanf(f, "%d", &s) : 0; if (f) fclose(f); if (what != 0xC040FF0B || n != 1) { errno = ENOTTY; return -1; } info[0] = 1 | 4 | 8; ((int *)info)[15] = s; return 0; }
#define ioctl(fd, what, info) told_ioctl(fd, what, (void *)(info))
"""


def ok(good, what):
    global bad
    print(("ok: " if good else "BAD: ") + what, flush=True); bad += not good


def pages():     # the page processes of this test's Browser, the newest last
    out = []
    for p in filter(str.isdigit, os.listdir("/proc")):
        try:
            if open(f"/proc/{p}/comm").read().strip() == "WebKitWebProces" and f"HOME={T}/home\0" in open(f"/proc/{p}/environ").read(): out.append((int(open(f"/proc/{p}/stat").read().rsplit(")", 1)[1].split()[19]), int(p)))
        except OSError: pass
    return [p for _, p in sorted(out)]


def new(old, seconds=60):     # the page's process that isn't one of these, once its page has had time to load
    end = time.time() + seconds
    while time.time() < end and not set(pages()) - set(old): time.sleep(.3)
    time.sleep(4); n = [p for p in pages() if p not in old]; return n[-1] if n else 0


def has(p):
    try: e = dict(x.split("=", 1) for x in open(f"/proc/{p}/environ").read().split("\0") if "=" in x)
    except OSError: return "no process"
    return " ".join(filter(None, (e.get(k) for k in ("JSC_useBaselineJIT", "WEBKIT_COMPILER_SHARE_KB", "WEBKIT_COMPILER_TIMES", "JSC_thresholdForJITAfterWarmUp")))) or "off"


def says(what): return what in subprocess.run(["xwininfo", "-root", "-tree"], capture_output=True, text=True).stdout
def told(): return open(T + "/told").read().splitlines() if os.path.exists(T + "/told") else []
def key(k): m = re.search(rf"^{k}=(.*)$", open(INI).read() if os.path.exists(INI) else "", re.M); return m[1] if m else ""
def env(): return dict({k: v for k, v in os.environ.items() if not k.startswith("XDG_")}, HOME=T + "/home", PATH=T + "/bin:" + os.environ["PATH"], NO_AT_BRIDGE="1", GSETTINGS_BACKEND="memory", WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1")


def start(page="a", before=()):
    global browser
    open(T + "/told", "w").close(); old = pages(); cpu = max(os.sched_getaffinity(0)); e = env()
    browser = subprocess.Popen([*before, "env", *(f"{k}={v}" for k, v in e.items()), "taskset", "-c", str(cpu), "dbus-run-session", "--", "sh", "-c", 'echo "$DBUS_SESSION_BUS_ADDRESS" > "$HOME/bus"; exec "$0" "$1"', T + "/g4-browser", f"file://{T}/{page}.html"], stdout=open(T + "/log", "w"), stderr=subprocess.STDOUT, start_new_session=True)
    return new(old)


def second_tab(page): old = pages(); subprocess.run([T + "/g4-browser", f"file://{T}/{page}.html"], env=dict(env(), DBUS_SESSION_BUS_ADDRESS=open(T + "/home/bus").read().strip()), timeout=60, capture_output=True); return new(old)
def crash(p, how=signal.SIGABRT): old = pages(); os.kill(p, how); return new(old)


def end():
    for p in [int(p) for p in filter(str.isdigit, os.listdir("/proc"))]:
        try:
            if f"HOME={T}/home\0" in open(f"/proc/{p}/environ").read(): os.kill(p, signal.SIGTERM)
        except OSError: pass
    browser.wait(20); time.sleep(1)


try:
    os.makedirs(T + "/home/.config/g4-browser"); os.makedirs(T + "/bin"); flags = lambda p: shlex.split(subprocess.run(["pkg-config", "--cflags", "--libs", *p.split()], capture_output=True, text=True).stdout)
    h = open(src + "/compiler.h").read(); assert "g_get_num_processors()" in h
    for n in (1, 2):
        open(T + "/one.h", "w").write(h.replace("g_get_num_processors()", f"{n}u")); open(T + "/rules.c", "w").write(RULES)
        subprocess.run(["cc", "-O1", "-std=gnu11", "-Wall", "-Wextra", "-Wno-unused-parameter", "-o", T + "/rules", T + "/rules.c", *flags("glib-2.0")], check=True)
        r = subprocess.run([T + "/rules", f"{T}/rules{n}.ini", *["two"] * (n - 1)], capture_output=True, text=True); print(r.stdout, end="", flush=True); bad += r.returncode != 0
    os.makedirs(T + "/part"); subprocess.run(["cc", "-O1", "-w", "-shared", "-fPIC", "-I", src, "-o", T + "/part/g4-page.so", src + "/page-part.c", *flags("webkit2gtk-web-extension-4.1")], check=True)
    open(T + "/ends.h", "w").write(ENDS)
    subprocess.run(["cc", "-O1", "-std=gnu11", "-Wall", "-Wextra", "-Wno-unused-parameter", "-D_GNU_SOURCE=", "-include", T + "/ends.h", f'-DSTATUS="{T}/status"', f'-DPAGE_PART="{T}/part"', "-I", src, "-o", T + "/g4-browser", src + "/g4-browser.c", src + "/reader.c", *flags("webkit2gtk-4.1 libxml-2.0"), "-lm"], check=True)
    open(T + "/bin/notify-send", "w").write(f'#!/bin/sh\nshift 2; echo "$1: $2" >> {T}/told\n'); os.chmod(T + "/bin/notify-send", 0o755)
    for n, s in (("a", ""), ("b", ""), ("hungry", "<script>var l = []; setTimeout(function f() { for (var i = 0; i < 8; i++) l.push(new Uint8Array(4 << 20).fill(l.length + 1)); setTimeout(f, 5); }, 14000)</script>")): open(f"{T}/{n}.html", "w").write(f"<!DOCTYPE html><title>page {n}</title><p>{n}{s}")
    for mode, want in MODES.items():
        shutil.rmtree(T + "/home/.config"); os.makedirs(T + "/home/.config/g4-browser")
        open(INI, "w").write(f"[engine]\ncompiler={mode}\n")
        print(f"-- {mode}: a crash, and the same page crashes without the compiler too", flush=True); p = start(); ok(has(p) == want and says("page a"), "the page has the compiler: " + has(p))
        p = crash(p); ok(has(p) == "off" and says("page a"), "it's opened once more, without: " + has(p)); ok(len(told()) == 1 and key("compiler-crash") != "", "the person is told once, and it's noted"); print("    " + " | ".join(told()))
        p = crash(p); ok(says("stopped working") and not key("compiler-crash") and len(told()) == 1, "the page says that it stopped, nothing is noted any more"); ok(has(p) == want, "the compiler is back: " + has(p)); end()
        print(f"-- {mode}: a crash; one of a page that never had the compiler; the Browser opened again, and another", flush=True); p = start(); p = crash(p); first = key("compiler-crash"); q = second_tab("b"); ok(has(q) == "off" and says("page b"), "while it rests a new page has none: " + has(q))
        crash(q); ok(key("compiler-crash") == first and not key("compiler-off") and len(told()) == 1 and says("stopped working"), "its crash doesn't count"); end()
        p = start(); ok(has(p) == want, "the Browser opened again: " + has(p)); p = crash(p); ok(has(p) == "off" and key("compiler-off") != "" and len(told()) == 1, "the second: off is noted, the person is told"); print("    " + " | ".join(told())); end()
        p = start(); ok(has(p) == "off", "opened again: " + has(p)); end(); s = open(INI).read(); open(INI, "w").write(re.sub("(?m)^compiler-off=.*", "compiler-off=1-2", s))
        p = start(); ok(has(p) == want and key("compiler") == mode, "another engine: as chosen again: " + has(p)); end()
    print("-- auto: ended from outside, by signal 9 and without a last word", flush=True); shutil.rmtree(T + "/home/.config"); os.makedirs(T + "/home/.config/g4-browser"); open(INI, "w").write("[engine]\ncompiler=auto\n")
    open(T + "/status", "w").write("9"); p = start(); ok(has(p) == MODES["auto"], "the page has the compiler: " + has(p)); p = crash(p, signal.SIGKILL); time.sleep(4); ok(has(p) == "off" and says("page a"), "it's opened once more, without: " + has(p))
    ok(not key("compiler-crash") and not key("compiler-off"), "it isn't noted against the compiler"); ok(not told(), "and the person isn't told that it was"); q = second_tab("b"); ok(has(q) == MODES["auto"], "a new page has the compiler: " + has(q))
    q = crash(q, signal.SIGABRT); time.sleep(4); ok(key("compiler-crash") != "" and len(told()) == 1 and has(q) == "off", "one that has a last word still counts"); end(); os.remove(T + "/status")
    if subprocess.run("sudo -n true && command -v systemd-run && [ \"$(cat /proc/1/comm)\" = systemd ]", shell=True, capture_output=True).returncode: left = True; print("NOT TESTED: want of memory (no sudo, or no systemd here, as inside run.sh: start this test by itself for that)")
    else:
        print("-- ended by the kernel, in a group with 700 MB", flush=True); shutil.rmtree(T + "/home/.config"); os.makedirs(T + "/home/.config/g4-browser"); open(INI, "w").write("[engine]\ncompiler=auto\n"); kills = lambda: int(re.search(r"^oom_kill (\d+)", open("/proc/vmstat").read(), re.M)[1]); k = kills()
        p = start("hungry", ("sudo", "-n", "systemd-run", "--scope", "-q", "-p", "MemoryMax=700M", "-p", "MemorySwapMax=0", "-p", "OOMPolicy=continue", f"--uid={os.getuid()}", f"--gid={os.getgid()}", "--")); ok(has(p) == MODES["auto"], "the page has the compiler: " + has(p)); q = new([p], 90)
        ok(kills() > k and p not in pages() and says("stopped working"), "the kernel ended it, and the page says that it stopped"); ok(not key("compiler-crash") and not told() and has(q) == MODES["auto"], "it doesn't count, the compiler stays on"); end()
finally:
    if browser and browser.poll() is None: end()
    if bad and os.path.exists(T + "/log"): print(open(T + "/log", errors="replace").read()[-1500:])
    shutil.rmtree(T, ignore_errors=True)
print("%d faults" % bad); sys.exit(1 if bad else 77 if left else 0)
