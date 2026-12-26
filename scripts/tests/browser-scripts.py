#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Scripts kept ready between visits (browser/kept.h): the space they may take, what a page's crash does to them, and that sorting them never touches a file outside their folder, whatever a page's process
puts there. Needs a C compiler and glib; runs anywhere, in a folder of its own.
browser-scripts.py [KEPT.H [FILES]]: another kept.h than this copy's; a store of so many files for the time it takes (default 16,000: 4 GB of scripts as they are on real pages; here they are empty)."""
import os, shutil, subprocess, sys, tempfile, time
SRC = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__)))), "browser", "kept.h"); SRC = sys.argv[1] if len(sys.argv) > 1 else SRC; bad = 0
C = r"""#define _GNU_SOURCE
#include <gio/gio.h>
#include <stdlib.h>
#include "%s"
static void sorted(void)      /* until the thread is through; a new one has the program's name for a moment. (glib has threads of its own) */
{
	for (gboolean busy = TRUE; busy; ) {
		busy = FALSE;
		GDir *d = g_dir_open("/proc/self/task", 0, NULL); const char *n;
		while (d && (n = g_dir_read_name(d))) {
			g_autofree char *f = g_strdup_printf("/proc/self/task/%%s/comm", n), *c = NULL;
			busy |= atoi(n) != getpid() && g_file_get_contents(f, &c, NULL, NULL) && (!strcmp(c, "kept scripts\n") || !strcmp(c, "t\n"));
		}
		if (d) g_dir_close(d);
		if (busy) g_usleep(5000);
	}
}
int main(int argc, char **argv)
{
	if (!strcmp(argv[1], "mb")) { printf("%%d\n", kept_mb(argv[2], argv[3])); return 0; }
	if (!strcmp(argv[1], "apply")) {
		kept_apply(argv[2], argv[3]); sorted();
		printf("%%s %%s\n", g_getenv("WEBKIT_SCRIPT_CACHE_DIR") ? "kept" : "none", g_getenv("WEBKIT_SCRIPT_CACHE_SIZE_MB") ? g_getenv("WEBKIT_SCRIPT_CACHE_SIZE_MB") : "-");
		return 0;
	}
	/* crash DIR BEGUN:NOW...: pages that began and crashed then, seconds; the longest that the window waited, and the whole time, ms */
	gint64 t = g_get_monotonic_time(), most = 0;
	for (int i = 3; i < argc; i++) {
		char *now; gint64 begun = g_ascii_strtoll(argv[i], &now, 10), one = g_get_monotonic_time();
		gboolean at_once = now[1] == '+';      /* BEGUN:+NOW: before the thread is through with the last */
		if (!at_once) sorted();
		one = g_get_monotonic_time(); kept_crashed(argv[2], begun, atoll(now + 1)); most = MAX(most, g_get_monotonic_time() - one);
	}
	sorted(); printf("%%d %%d\n", (int)(most / 1000), (int)((g_get_monotonic_time() - t) / 1000));
	return 0;
}
""" % os.path.realpath(SRC)


def check(what, right, more=""):
    global bad
    bad += not right; print("ok:" if right else "BAD:", what, more, flush=True)


with tempfile.TemporaryDirectory(prefix="browser-scripts-") as T:
    open(T + "/t.c", "w").write(C); flags = subprocess.run(["pkg-config", "--cflags", "--libs", "gio-2.0"], capture_output=True, text=True, check=True).stdout.split()
    subprocess.run(["cc", "-O1", "-std=gnu11", "-Wall", "-Wextra", "-o", T + "/t", T + "/t.c", *flags], check=True)
    run = lambda *a, **e: subprocess.run([T + "/t", *map(str, a)], capture_output=True, text=True, check=True, env={**os.environ, **e}).stdout.split()
    ini, store, now, V = T + "/settings.ini", T + "/scripts", time.time(), "0a1b2c3d"; os.mkdir(store); crash = lambda *when: run("crash", store, *(when or ["100000:100030"]))

    def chosen(text): open(ini, "w").write("[engine]\n" + text); return int(run("mb", ini, store)[0])
    s = os.statvfs(store); auto = min(max(s.f_bavail * s.f_frsize // 2**20 // 20, 64), 256); near = lambda n: abs(n - auto) <= 1
    check("nothing chosen: 5% of the free disk, 64 to 256 MB", near(chosen("")), f"({auto} MB)"); check("none", chosen("scripts-mb=0\n") == 0); check("1024 MB", chosen("scripts-mb=1024\n") == 1024)
    check("4 GB is the most", chosen("scripts-mb=99999999999999999999999\n") == 4096); check("a word isn't a number", near(chosen("scripts-mb=lots\n"))); check("less than nothing isn't either", near(chosen("scripts-mb=-5\n")))
    check("for one start", run("mb", ini, store, G4_BROWSER_SCRIPTS_MB="7") == ["7"]); os.unlink(ini); check("no settings yet", near(int(run("mb", ini, store)[0])))

    def put(folder, **files):     # name=seconds since it was last used
        os.makedirs(f"{store}/{folder}", exist_ok=True)
        for n, ago in files.items(): p = f"{store}/{folder}/{n}.jsbc"; open(p, "w").write(folder + n); os.utime(p, (now - ago,) * 2)
    there = lambda folder=V: sorted(n.replace(".jsbc", "") for n in os.listdir(f"{store}/{folder}")) if os.path.isdir(f"{store}/{folder}") else None; aside = lambda since, n=0: f"{store}/{V}.{int(since)}-77-{n}.aside"
    put(V, old=8000, older=90000, late=100, ahead=-90000); open(f"{store}/{V}/total", "w").write("x" * 16); open(f"{store}/{V}/x.jsbc.5-1.tmp", "w").write("half"); open(store + "/stray", "w").write("x")
    crash(); check("a crash: what was used in the last hour, or tomorrow, is gone, and the count and what was half written with it", there() == ["old", "older"], str(there()))
    check("nothing else is left in the store", os.listdir(store) == [V], str(os.listdir(store))); check("what's put back is what it was", open(f"{store}/{V}/old.jsbc").read() == V + "old")
    crash("90000:100000"); check("a page that was open for three hours: what was used since", there() == ["older"])

    put(V, a=90000, b=90000); crash("100000:100030", "100040:100200"); check("two crashes within ten minutes: nothing is put back", not there(), str(there()))
    put(V, **{f"f{i}": 90000 for i in range(3000)}); crash("100000:100030", "100031:+100034"); check("also when the first is still being sorted", not there(), str(len(there() or [])))
    put(V, a=90000); crash("100000:100030", "100001:100032"); check("one crash that two tabs hear of is one", there() == ["a"]); crash("100000:100030", "100031:100700"); check("a second crash after more than ten minutes is a first one", there() == ["a"])

    put(V, a=90000, b=90000); os.rename(f"{store}/{V}", aside(now - 3600)); put(V, b=5); open(f"{store}/{V}/b.jsbc", "w").write("newer"); open(f"{store}/{V}/total", "w").write("x" * 16); start = lambda: run("apply", ini, store)
    was = start(); check("a Browser that was ended in the middle: the next one puts the rest back, to be counted anew", there() == ["a", "b"] and was == ["kept", str(auto)], str(was)); check("and a script kept meanwhile stays", open(f"{store}/{V}/b.jsbc").read() == "newer")
    start(); check("a start with nothing aside changes nothing", there() == ["a", "b"]); run("crash", T + "/none", "1:2"); check("no store", not os.path.exists(T + "/none"))
    open(ini, "w").write("[engine]\nscripts-mb=0\n"); was = start(); check("none is chosen: the pages aren't told of a store, and what's in it is gone", was == ["none", "-"] and os.listdir(store) == [], str(was) + str(os.listdir(store))); os.unlink(ini)

    # what a page's process could put there: links to a folder that isn't the store's. Its files must all be there afterwards, and nothing new.
    out = T + "/outside"; os.makedirs(out + "/inner"); mine = {}
    for i, n in enumerate(("a.jsbc", "b.jsbc", "total", "letter.txt", "inner/c.jsbc")): p = f"{out}/{n}"; open(p, "w").write(n); os.utime(p, (now - 90000 - i,) * 2)
    look = lambda: sorted((os.path.relpath(os.path.join(d, f), out), os.path.getsize(os.path.join(d, f)), int(os.path.getmtime(os.path.join(d, f)))) for d, _, fs in os.walk(out) for f in fs); mine = look()
    def safe(what, left=None):
        ok = look() == mine; check(what + ": nothing outside is touched", ok, "" if ok else f"left: {[f[0] for f in look()]}"); links = [os.path.join(d, x) for d, ds, fs in os.walk(store) for x in ds + fs if os.path.islink(os.path.join(d, x))]
        check("  and no link is left in the store, nor anything aside", not links and not [n for n in os.listdir(store) if n != V], str(os.listdir(store)))
        for d, _, fs in os.walk(out):      # (as before, for the next one)
            for f in fs: os.unlink(os.path.join(d, f))
        for i, n in enumerate(("a.jsbc", "b.jsbc", "total", "letter.txt", "inner/c.jsbc")): os.makedirs(os.path.dirname(f"{out}/{n}"), exist_ok=True); p = f"{out}/{n}"; open(p, "w").write(n); os.utime(p, (now - 90000 - i,) * 2)
    for how, act in (("a crash", crash), ("a start", start)):
        shutil.rmtree(store); os.mkdir(store)
        os.symlink(out, store + "/link"); act(); safe(f"{how}, a link to a folder as an entry")
        os.symlink(out, aside(now)); act(); safe(f"{how}, a link that's named like what's put aside"); os.symlink(out, store + "/x.aside"); act(); safe(f"{how}, another one"); shutil.rmtree(store); os.mkdir(store)
        os.symlink(out, f"{store}/{V}"); os.makedirs(aside(now)); open(aside(now) + "/new.jsbc", "w").write("x"); os.utime(aside(now) + "/new.jsbc", (now - 90000,) * 2); act(); left = there(); safe(f"{how}, a link where scripts are put back"); check("  and the script is back, in a folder of the store's own", left == ["new"], str(left)); shutil.rmtree(store); os.mkdir(store)
        put(V, keep=90000); os.symlink(out, f"{store}/{V}/dir.jsbc"); os.symlink(out + "/a.jsbc", f"{store}/{V}/file.jsbc"); crash("100000:100030"); left = there(); safe(f"{how}, links among the scripts"); check("  and the script beside them is back", left == ["keep"], str(left))
        put(V, keep=90000); os.makedirs(f"{store}/{V}/deep/deeper/deepest"); os.symlink(out, f"{store}/{V}/deep/deeper/link"); open(f"{store}/{V}/deep/deeper/deepest/f", "w").write("x"); os.rename(f"{store}/{V}", aside(now)); act(); left = there(); safe(f"{how}, folders within folders, and a link in them"); check("  and they're gone, and the script beside them is back", left == ["keep"], str(left))
    shutil.rmtree(store); n = int(sys.argv[2]) if len(sys.argv) > 2 else 16000; put(V, **{f"f{i}": 90000 + i for i in range(n)}); wait, whole = map(int, crash())
    check(f"{n} files: all back", len(there()) == n); check("and the window waits less than 20 ms", wait < 20, f"({wait} ms; sorted after {whole} ms, on another thread)")
print(f"{bad} faults"); sys.exit(bad > 0)
