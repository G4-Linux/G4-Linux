#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Makes reference.c, what the window's bars are held against, from one Mac's results: reference.py FULL.json[,FULL2.json...] QUICK.json "NAME" > reference.c
Numbers only from results of g4-bench on that Mac: nothing here is typed in or worked out. Of several full runs, each test's is the middle one."""
import json, statistics, sys
fulls, quick = [json.load(open(p)) for p in sys.argv[1].split(",")], json.load(open(sys.argv[2]))
full = fulls[0]
name = sys.argv[3]
assert all(f["run"]["mode"] == "full" for f in fulls) and quick["run"]["mode"] == "quick"
for r in fulls + [quick]:
    assert r["run"]["finished"] and r["conditions"]["timed_by"] == "time base" and r["program"]["version"] == full["program"]["version"]
    assert r["system"]["kernel_build"] == full["system"]["kernel_build"]
    # (clock_mhz is what the kernel said at that moment, and it changes)
    for key in ("model", "processor", "bus_mhz"): assert r["mac"][key] == full["mac"][key], key
# (results from before 23 December 2026 don't have the top speed: json.c, mac_clock_measured)
top = full["mac"].get("clock_top_mhz") or full["mac"]["clock_measured_mhz"] * 129.87 / 128
q = {t["name"]: t["median"] for t in quick["tests"] if t["state"] == "ok"}
f = {}
for r in fulls:
    for t in r["tests"]:
        if t["state"] == "ok": f.setdefault(t["name"], []).append(t["median"])
num = lambda v: repr(v) if v else "NAN"
print("""/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Made by tests/reference.py from results of g4-bench %s on one Mac: a %s at %.0f MHz, %s, Linux %s, %s.
 * The middle of each test: in the full runs of %s, and in the quick run of %s. */
#include "app.h"
#include "g4tr.h"

#include <math.h>
#include <string.h>

const char reference_name[] = N_("%s"), reference_date[] = "%s";
const struct measured reference[] = {""" % (full["program"]["version"], full["mac"]["model"], top, full["system"]["name"], full["system"]["kernel"], full["system"]["c_library"], ", ".join(r["date"] for r in fulls), quick["date"], name, full["date"]))
for n, v in f.items(): print('\t{ "%s", %s, %s },' % (n, num(statistics.median(v)), num(q.get(n))))
print("""	{ NULL, NAN, NAN }
};

double reference_of(const char *test, gboolean full)
{
	for (const struct measured *m = reference; m->test; m++) if (!strcmp(m->test, test)) return full ? m->full : m->quick;
	return NAN;
}""")
