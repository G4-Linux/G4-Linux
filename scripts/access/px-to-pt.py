#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Text sizes in our GTK CSS from pixels to points, so that Settings > Accessibility > Text size reaches them.

GTK 3 never scales a size in px; one in pt follows Xft/DPI, which that setting raises. At 96 dots an inch
(G4 Linux's own: branding/desktop/Xresources; GTK's when nothing is said) N px is exactly 0.75 N pt, and
every size we use is a multiple of 0.5 px, so 0.75 N and GTK's way back (pt * 96 / 72) are exact: the
same double, the same text. A size that wouldn't come back exactly is refused.

  px-to-pt.py [--check] [ROOT]    change the files under ROOT (the repository's top, by default) and list them
                                  --check: change nothing; 1 if any size in px is left (for the tests)
"""
import pathlib
import re
import sys

WHERE = [("apps", (".c", ".h")), ("shell", (".c", ".h")), ("help", (".c",)), ("radio", (".c",)),
         ("branding/desktop/theme/gtk-3.0", (".css",))]
SIZE = re.compile(r"(font-size:\s*)(\d+(?:\.\d+)?)px")


def points(m):
    px = float(m[2])
    pt = px * 0.75
    text = ("%.4f" % pt).rstrip("0").rstrip(".")
    if float(text) * 96.0 / 72.0 != px:
        sys.exit("px-to-pt.py: %spx isn't exact in points" % m[2])
    return m[1] + text + "pt"


def main():
    args = sys.argv[1:]
    check = "--check" in args
    rest = [a for a in args if a != "--check"]
    root = pathlib.Path(rest[0]) if rest else pathlib.Path(__file__).resolve().parents[2]
    total = 0
    for folder, kinds in WHERE:
        for f in sorted((root / folder).rglob("*")):
            if f.suffix not in kinds or not f.is_file() or "tests" in f.parts:
                continue
            old = f.read_bytes().decode("utf-8", "surrogateescape")
            new, n = SIZE.subn(points, old)
            if n:
                total += n
                print("%4d  %s" % (n, f.relative_to(root)))
                if not check:
                    f.write_bytes(new.encode("utf-8", "surrogateescape"))
    print("%d sizes %s" % (total, "still in px" if check else "changed"))
    return 1 if check and total else 0


sys.exit(main())
