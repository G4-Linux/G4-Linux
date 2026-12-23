#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Makes noise.c: how much the middle of a run moves from one run to the next on one Mac with nothing changed. noise.py A.json B.json [C.json...] > noise.c
What a run's own rounds explain is taken off. A few runs say little about a single test: it may have come out the same by luck. So each test
gets the larger of what it did itself and what the tests of its kind did together (a root of the mean square). Prints what it did to stderr."""
import json, math, re, statistics as st, sys
runs = [json.load(open(p)) for p in sys.argv[1:]]
assert len(runs) >= 2 and all(r["run"]["mode"] == "full" and r["run"]["finished"] for r in runs)
for part, key in (("mac", "model"), ("system", "kernel_build"), ("system", "c_library_code"), ("program", "version")): assert len({r[part][key] for r in runs}) == 1, key
def kind(name):
    """Where the time goes: the processor's part, the cache its memory is in, or the kernel's."""
    a = name.split("."); size = next((int(m[1]) * (1024 if m[2] == "m" else 1) for m in (re.fullmatch(r"(\d+)([km])", x) for x in a) if m), None)
    if a[0] == "cpu": return ".".join(a[:2]) if a[1] == "vec" else "cpu"
    if a[0] in ("mem", "libc"): return a[0] + (" small" if size is None or size <= 32 else " second level" if size <= 512 else " large")
    return "disk" if a[0] == "disk" else "kernel " + ("calls" if a[1] == "call" else "faults" if a[1] == "fault" else "rest")
tests = {}
for r in runs:
    usual = sorted(x for t in r["tests"] for q in t["rounds"] for x in q["mhz"] if x); usual = usual[int(len(usual) * .9)]
    for t in r["tests"]:
        if t["state"] != "ok": continue
        m = [math.log(st.median(q["samples"])) for q in t["rounds"] if q["samples"] and not (q["other"] or 0) > .2 and min(q["mhz"]) >= .97 * usual]
        if len(m) >= 3: tests.setdefault(t["name"], []).append((st.mean(m), st.variance(m) / len(m)))
own, kinds = {}, {}
for n, v in tests.items():
    if len(v) < 2: continue
    own[n] = st.variance([x[0] for x in v]) - st.mean([x[1] for x in v]); kinds.setdefault(kind(n), []).append(own[n])
of = {k: math.sqrt(max(0, st.mean(v))) for k, v in kinds.items()}
for k in sorted(of): print("%-22s %3d tests  %.2f%%" % (k, len(kinds[k]), of[k] * 100), file=sys.stderr)
print("""/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Made by tests/noise.py from %d full runs of g4-bench %s on one Mac (%s, Linux %s) with nothing changed between them: %s.
 * How much the middle of a run moves from one run to the next, beyond what the run's own rounds show: a standard deviation, 0.01 is 1%%. */
#include "bench.h"

#include <string.h>

static const struct { const char *test; float moves; } noise[] = {""" % (len(runs), runs[0]["program"]["version"], runs[0]["mac"]["model"], runs[0]["system"]["kernel"], ", ".join(r["date"] for r in runs)))
for n in own: print('\t{ "%s", %.4ff },' % (n, max(of[kind(n)], math.sqrt(max(0, own[n])))))
print("""};

double moves_of(const char *test)
{
	for (size_t i = 0; i < sizeof noise / sizeof *noise; i++) if (!strcmp(noise[i].test, test)) return noise[i].moves;
	return 0;
}""")
