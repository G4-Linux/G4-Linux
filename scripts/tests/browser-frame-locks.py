#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A page with a service worker, and in it a frame from another site whose script looks at navigator.locks, asks for a lock every second time, and loads itself anew: the page's
process has to stay the same one. WebKitGTK 2.52.6 ends it when the frame goes (WebKit bug 314863; our patch 0301). Then the same without a service worker, for comparison:
that was right before, too. It's browser-rounds.py with little to compute, and takes the same things from the environment. In the forge VM, less than a minute:

  browser-frame-locks.py                      the Browser and the engine in the build root (~/work/buildroot-ppc), as a G4's own code under qemu
  ROUNDS_G4=ROOT browser-frame-locks.py       the ones in another root; ROUNDS_OVER=FOLDER lays a package over it that isn't installed there
  ROUNDS_HERE=1 browser-frame-locks.py        on a G4 itself: the installed ones
  ROUNDS_G4= browser-frame-locks.py           this machine's own WebKitGTK: with 2.54 it's right without the patch, so that says nothing about our engine

It ends with 2 where there's no engine for a G4, or nothing to run it with.
"""
import os, shutil, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__)); bad = 0; env = dict({"ROUNDS_TURNS": "1", "ROUNDS_REST": "3", "ROUNDS_MOST": "600"}, **os.environ)
if env.get("ROUNDS_HERE") != "1":
    root = env.setdefault("ROUNDS_G4", os.path.expanduser(os.environ.get("G4_BUILDROOT") or "~/work/buildroot-ppc"))
    missing = [root + f for f in ("/usr/bin/g4-browser", "/usr/lib/libwebkit2gtk-4.1.so.0") if root and not os.path.exists(root + f)] + [p for p in ("xvfb-run", "dbus-run-session") + (("qemu-ppc", "bwrap") if root else ()) if not shutil.which(p)]
    if missing: print("can't be run here, not there: " + ", ".join(missing), file=sys.stderr); sys.exit(2)
for what, kinds in (("with a service worker", ["locks"]), ("without one", ["locks", "alone"])):
    print(f"== {what}", flush=True); bad += subprocess.run([sys.executable, here + "/browser-rounds.py", "8", *kinds], env=env).returncode != 0
print("bad" if bad else "all as it should be"); sys.exit(bad > 0)
