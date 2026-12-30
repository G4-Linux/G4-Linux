#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The Dock's programs kept ready: what has to agree does (anywhere with Python; nothing is built):

  scripts/tests/ready-same.py

g4-shell and System Settings read the same list and the same limits (g4ready.h), every program that lingers has the same
linger.h, each program on the list can wait (it calls linger_can_wait, or has the action "get-ready"), under the id it has, and g4-wm, the compositor and
the tests mean the same workspace by "the one where windows wait"."""
import glob, hashlib, os, re, sys

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../.."))
bad = 0


def ok(what, wrong):
    global bad
    print(f"   {'FAILED' if wrong else 'ok'}: {what}{': ' + '; '.join(wrong) if wrong else ''}")
    bad |= bool(wrong)


def read(path):
    return open(path, encoding="utf-8").read()


def same(paths):
    sums = {p: hashlib.sha256(open(p, "rb").read()).hexdigest() for p in paths}
    return [f"{p} differs from {paths[0]}" for p in paths if sums[p] != sums[paths[0]]] or ["fewer than two"] * (len(paths) < 2)


ok("g4ready.h is one file", same(sorted(glob.glob("apps/*/g4ready.h") + glob.glob("shell/g4ready.h"))))
ok("linger.h is one file", same(sorted(glob.glob("apps/*/linger.h"))))
programs = re.findall(r'\{"(g4-[a-z]+)", "([\w.]+)", (TRUE|FALSE)\}', read("shell/g4ready.h"))
wrong = ["none read"] * (not programs)
for cmd, app, runs in programs:
    source = "".join(read(p) for p in sorted(glob.glob(f"apps/{cmd[3:]}/*.[ch]")))
    calls = '"get-ready"' if runs == "TRUE" else "linger_can_wait("
    wrong += [f"{cmd} has no {calls}"] * (calls not in source) + [f"{cmd} isn't {app}"] * (f'"{app}"' not in source)
ok(f"each of the {len(programs)} programs on the list can wait", wrong)
wm = int(re.search(r"#define WAITING_DESKTOP (0x[0-9A-F]+)", read("apps/wm/wm.h"))[1], 16)
others = {"shell/g4-compositor.c": int(re.search(r"#define WAITING_DESKTOP (0x[0-9A-F]+)", read("shell/g4-compositor.c"))[1], 16),
          "scripts/tests/ready-lib.sh": int(re.search(r"READY_WAITS=(\d+)", read("scripts/tests/ready-lib.sh"))[1])}
ok("the workspace where windows wait has one number", [f"{p} says {n:#x}, g4-wm {wm:#x}" for p, n in others.items() if n != wm])
print("READY:", "failed" if bad else "passed")
sys.exit(bad)
