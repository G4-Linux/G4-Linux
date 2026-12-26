#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Scripts kept ready between visits (browser/kept.h): the space they may take, and what a page's crash does to them. Needs a C compiler and glib; runs anywhere, in a folder of its own.
browser-scripts.py [FILES]: a store of so many files for the time it takes (default 16,000: 4 GB of scripts as they are on real pages; here they are empty)."""
import os, subprocess, sys, tempfile, time
SRC = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__)))), "browser"); bad = 0
C = r"""#define _GNU_SOURCE
#include <gio/gio.h>
#include <stdlib.h>
#include "kept.h"
int main(int argc, char **argv)
{
	(void)argc;
	if (!strcmp(argv[1], "mb")) { printf("%d\n", kept_mb(argv[2], argv[3])); return 0; }
	gint64 t = g_get_monotonic_time();
	kept_aside(argv[2], atoll(argv[3]));
	gint64 waited = g_get_monotonic_time() - t;
	static GMutex none; (void)none;
	for (gboolean left = TRUE; left; ) {       /* until nothing's aside any more */
		g_usleep(20000); left = FALSE;
		GDir *d = g_dir_open(argv[2], 0, NULL); const char *n;
		while (d && (n = g_dir_read_name(d))) left |= g_str_has_suffix(n, KEPT_ASIDE);
		if (d) g_dir_close(d);
	}
	printf("%d %d\n", (int)(waited / 1000), (int)((g_get_monotonic_time() - t) / 1000));
	return 0;
}
"""


def check(what, right, more=""):
    global bad
    bad += not right; print("ok:" if right else "BAD:", what, more, flush=True)


with tempfile.TemporaryDirectory(prefix="browser-scripts-") as T:
    open(T + "/t.c", "w").write(C); flags = subprocess.run(["pkg-config", "--cflags", "--libs", "gio-2.0"], capture_output=True, text=True, check=True).stdout.split()
    subprocess.run(["cc", "-O1", "-std=gnu11", "-Wall", "-Wextra", "-I", SRC, "-o", T + "/t", T + "/t.c", *flags], check=True)
    run = lambda *a, **e: subprocess.run([T + "/t", *map(str, a)], capture_output=True, text=True, check=True, env={**os.environ, **e}).stdout.split()
    ini, store, now = T + "/settings.ini", T + "/scripts", time.time(); os.mkdir(store)

    def chosen(text): open(ini, "w").write("[engine]\n" + text); return int(run("mb", ini, store)[0])
    s = os.statvfs(store); auto = min(max(s.f_bavail * s.f_frsize // 2**20 // 20, 64), 256); near = lambda n: abs(n - auto) <= 1
    check("nothing chosen: 5% of the free disk, 64 to 256 MB", near(chosen("")), f"({auto} MB)"); check("none", chosen("scripts-mb=0\n") == 0); check("1024 MB", chosen("scripts-mb=1024\n") == 1024)
    check("4 GB is the most", chosen("scripts-mb=99999999999999999999999\n") == 4096); check("a word isn't a number", near(chosen("scripts-mb=lots\n"))); check("less than nothing isn't either", near(chosen("scripts-mb=-5\n")))
    check("for one start", run("mb", ini, store, G4_BROWSER_SCRIPTS_MB="7") == ["7"]); os.unlink(ini); check("no settings yet", near(int(run("mb", ini, store)[0])))

    def put(folder, **files):     # name=seconds since it was last used
        os.makedirs(f"{store}/{folder}", exist_ok=True)
        for n, ago in files.items(): p = f"{store}/{folder}/{n}.jsbc"; open(p, "w").write(folder + n); os.utime(p, (now - ago,) * 2)
    there = lambda folder: sorted(n.replace(".jsbc", "") for n in os.listdir(f"{store}/{folder}"))
    put("0a1b2c3d", old=8000, older=90000, late=100, ahead=-90000); open(store + "/0a1b2c3d/total", "w").write("x" * 16); open(store + "/0a1b2c3d/x.jsbc.5-1.tmp", "w").write("half"); open(store + "/stray", "w").write("x")
    run("aside", store, 30); check("a crash: what was used in the last hour, or tomorrow, is gone, and the count and what was half written with it", there("0a1b2c3d") == ["old", "older"], str(there("0a1b2c3d")))
    check("nothing else is left in the store", os.listdir(store) == ["0a1b2c3d"], str(os.listdir(store))); check("what's put back is what it was", open(store + "/0a1b2c3d/old.jsbc").read() == "0a1b2c3dold")
    run("aside", store, 10000); check("a page that was open for three hours: what was used since", there("0a1b2c3d") == ["older"])
    put("0a1b2c3d", a=90000, b=90000); os.rename(store + "/0a1b2c3d", f"{store}/0a1b2c3d.{int(now) - 3600}-77-0.aside"); put("0a1b2c3d", b=5); open(store + "/0a1b2c3d/b.jsbc", "w").write("newer")
    run("aside", store, -1); check("a Browser that was ended in the middle: the next one puts the rest back", there("0a1b2c3d") == ["a", "b", "older"]); check("and a script kept meanwhile stays", open(store + "/0a1b2c3d/b.jsbc").read() == "newer")
    run("aside", store, -1); check("a start with nothing aside changes nothing", there("0a1b2c3d") == ["a", "b", "older"])
    run("aside", T + "/none", 30); check("no store", not os.path.exists(T + "/none"))
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 16000; put("0a1b2c3d", **{f"f{i}": 90000 + i for i in range(n)}); wait, whole = map(int, run("aside", store, 30))
    check(f"{n} files: all back, and the newer script is gone", len(there("0a1b2c3d")) == n + 2); check("and the window waits less than 20 ms", wait < 20, f"({wait} ms; sorted after {whole} ms, on another thread)")
print(f"{bad} faults"); sys.exit(bad > 0)
