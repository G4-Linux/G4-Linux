#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""How far words stand out (WCAG's contrast ratio), from the CSS that g4-settingsd really makes.

  access-contrast.py            Increase contrast on: words 7:1 (4.5 in dark on the accent), edges 3:1, every accent
  access-contrast.py --default  the desktop as it is: a table, no judgement
Needs cc and GLib (pkg-config)."""
import os
import re
import subprocess
import sys
import tempfile

TOP = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
THEME = TOP + "/branding/desktop/theme/gtk-3.0"
DUMP = """#include "appearance.h"
char *g4_system_path(const char *p) { return g_strdup(p); }
char *g4_config_file(const char *n) { return g_strdup(n); }
int main(int c, char **v) { Appearance a = {0}; (void)c; a.accent = atoi(v[1]); a.accent_chosen = TRUE; a.highlight = -1;
a.contrast = atoi(v[3]); g_print("%s", appearance_colours_css(&a, atoi(v[2]), v[4])); return 0; }"""
SURFACES = ["window", "content", "sidebar", "toolbar", "header", "row_alt", "menu", "panel", "search"]


def colours(css):
    got = {}
    css = re.sub(r'@import url\("([^"]+)"\);', lambda m: open(m[1]).read(), css)
    for name, value in re.findall(r"@define-color g4_(\w+) (#[0-9a-fA-F]{6})\s*;", re.sub(r"/\*.*?\*/", "", css, flags=re.S)):
        got[name] = value
    return got


def lum(c):
    v = [int(c[i:i + 2], 16) / 255 for i in (1, 3, 5)]
    v = [x / 12.92 if x <= .04045 else ((x + .055) / 1.055) ** 2.4 for x in v]
    return .2126 * v[0] + .7152 * v[1] + .0722 * v[2]


def ratio(a, b):
    a, b = sorted((lum(a), lum(b)))
    return (b + .05) / (a + .05)


def main():
    plain = "--default" in sys.argv
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        open(d + "/dump.c", "w").write("#include <stdlib.h>\n" + DUMP)
        flags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "glib-2.0", "gio-2.0"], text=True).split()
        src = TOP + "/apps/settings"
        subprocess.check_call(["cc", "-I", src, d + "/dump.c", src + "/appearance.c", src + "/kv.c", "-o", d + "/dump", *flags, "-lm"])
        for dark in (0, 1):
            for accent in range(1 if plain else 8):
                c = colours(subprocess.check_output([d + "/dump", str(accent), str(dark), "0" if plain else "1", THEME], text=True))
                rows = [(w, s, ratio(c[w], c[s]), 7) for w in ("text", "text_secondary", "text_tertiary", "sidebar_heading", "link")
                        for s in (["sidebar"] if w == "sidebar_heading" else SURFACES)] if not accent else []
                rows += [(e, s, ratio(c[e], c[s]), 3) for e in ("border", "separator") for s in ("window", "content")] if not accent else []
                rows += [("white", "accent %d %s" % (accent, c["accent"]), ratio("#ffffff", c["accent"]), 4.5 if dark else 7)]
                for word, surface, r, want in rows:
                    if plain:
                        print("%-5s %-16s on %-18s %4.1f%s" % ("dark" if dark else "light", word, surface, r, "" if r >= 4.5 or want == 3 else "  < 4.5"))
                    elif r < want:
                        bad += 1
                        print("FAIL %s %s on %s: %.2f, wanted %s" % ("dark" if dark else "light", word, surface, r, want))
    if not plain:
        print("%d failed" % bad)
    return 1 if bad else 0


sys.exit(main())
