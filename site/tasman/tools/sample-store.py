#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What the App Store finds on the sample computer, for the launch page's screenshots: G4 Linux's own apps as the disc
has them, a few more from its shelves (this tree's shell/store.conf), and three with a newer version waiting.

    sample-store.py DIR        makes DIR/pkg (G4_STORE_PKGDB) and DIR/Packages (G4_STORE_INDEX)
    sample-store.py DIR disc   only what the disc has, with nothing newer

The versions are samples: all that matters here is which of an app's two is the newer."""
import configparser
import os
import pathlib
import shutil
import sys

SRC = os.environ.get("G4SITE_SRC") or str(next(p for p in pathlib.Path(__file__).resolve().parents if (p / ".git").exists()))
D = sys.argv[1]
conf = configparser.RawConfigParser(strict=False, interpolation=None)
conf.optionxform = str
conf.read(SRC + "/shell/store.conf", encoding="utf-8")
shelf = {n: conf[n] for n in conf.sections() if "package" in conf[n] and not conf[n].get("untested")}
# (from the App Store, not the disc: its version here, and the newest. Some leave its shelves until they're mended: the first
# three of NEWER that are there, and what there is of the others)
NEWER = {"Radio": ("27", "27.1"), "Geany": ("2.0", "2.1"), "Git": ("2.51.0", "2.52.0"),
         "Transmission": ("4.1.3", "4.1.4"), "WeeChat": ("4.7.0", "4.7.1"), "AbiWord": ("3.0.6", "3.0.7")}
MORE = {n: v for n, v in list((n, v) for n, v in NEWER.items() if n in shelf)[:3]}
MORE.update((n, (v, v)) for n, v in (("Tux Paint", "0.9.35"), ("The Battle for Wesnoth", "1.18.5"), ("Gnumeric", "1.12.59"), ("Vim", "9.1"))
            if n in shelf)
NOT_ON_THE_DISC = ("g4linux/mac-look", "g4linux/play", "g4linux/dictionary-data", "g4linux/radio")
have = {n: ("27", "27") for n, a in shelf.items() if a["package"].startswith("g4linux/")
        and a["package"] not in NOT_ON_THE_DISC and not a.get("before")}
assert sum(1 for now, new in MORE.values() if now != new) == 3, "fewer than three of these are on the shelves: %s" % ", ".join(NEWER)
if sys.argv[2:] != ["disc"]:
    have.update(MORE)
shutil.rmtree(D + "/pkg", ignore_errors=True)
lines = ["PACKAGES: %d" % len(have), ""]
for name, (now, new) in have.items():
    p = shelf[name]["package"]
    os.makedirs("%s/pkg/%s-%s" % (D, p, now))
    lines += ["CPV: %s-%s" % (p, new), "SIZE: 4200000", ""]
open(D + "/Packages", "w").write("\n".join(lines) + "\n")
print("sample-store: %s: %d apps, newer: %s" % (D, len(have), ", ".join(n for n, v in have.items() if v[0] != v[1])))
