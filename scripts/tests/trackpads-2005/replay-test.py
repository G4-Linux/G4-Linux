#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""replay.py with made-up minutes: does it tell better from no better, and a lost touch?      replay-test.py APPLETOUCH.C (the bare Linux's)"""
import contextlib, importlib.util, io, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); spec = importlib.util.spec_from_file_location("replay", HERE + "/replay.py"); P = importlib.util.module_from_spec(spec); spec.loader.exec_module(P)
bad = 0
def ok(what, good):
    global bad; print("ok  " if good else "FAIL", what); bad += not good
if len(sys.argv) != 2: sys.exit(__doc__)
x, y = list(range(1, 27)), list(range(101, 117)); ok("packets are built as the recorder takes them apart", P.R.sensors(0x30A, P.packet(0x30A, x, y, 1)) == (x, y, 1) and P.R.sensors(0x214, P.packet(0x214, x[:20], y[:9], 0)) == (x[:20], y[:9], 0))
with tempfile.TemporaryDirectory() as d:
    got = {}
    for w in ("calm", "drift"):
        subprocess.run([sys.executable, HERE + "/made_up.py", d + "/" + w, w], check=True); out = io.StringIO()
        with contextlib.redirect_stdout(out): got[w] = P.main(sys.argv[1], d + "/" + w)
        print("== " + w); print(out.getvalue())
c, f = got["calm"], got["drift"]
ok("the same driver is no better than itself", not c["as it is, 5"]["better"] and not c["as it is, 7"]["better"])
ok("0019 at 5: a resting finger goes less way, nothing lost: better", c["0019, 5"]["better"] and c["0019, 5"]["lost"] == 0)
ok("at 9 a very light touch is lost: not better, however still it is", c["0019, 9"]["lost"] == 1 and c["0019, 9"]["way"] < c["as it is, 5"]["way"] and not c["0019, 9"]["better"])
ok("drift: the driver as it is still has a way to be compared with", f["as it is, 5"]["way"] is not None)
print("%d failed" % bad); sys.exit(bad > 0)
