#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Every picture of G4 Linux's icon set, as SVG: draw.py OUT -> OUT/{set,accent/ID,tint/ID,things}/NAME[-32|-24|-16].svg
(NAME.svg is for 48 pixels and up). See STYLE.md."""
import os, runpy, sys
H = os.path.dirname(os.path.abspath(__file__)); out = os.environ["G4_ICONS_OUT"] = os.path.abspath(sys.argv[1]); os.makedirs(out + "/set", exist_ok=True)
sys.dont_write_bytecode = True
base = runpy.run_path(H + "/base.py")
for n in ("browser", "mail", "music", "settings", "terminal", "calendar"): base["write"](out + "/set", n)
for p in ("dock", "apps", "things", "tint"): runpy.run_path(f"{H}/{p}.py", run_name="draw")
