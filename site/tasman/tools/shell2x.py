#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The menu bar's G4 at 2x, for the launch page's screenshots: g4-shell sets it pixel by pixel for a G4's own 1x
screen (menu-mark.h), which a 2x screen shows as blocks. In a scratch copy of shell/, never the tree's, it's
drawn instead from the mark's own outline (mark.h, by the same make-mark.py), in the same place and colour.

    python3 shell2x.py ~/work/site27/build/shell2
"""
import os
import sys

path = os.path.join(sys.argv[1], "g4-shell.c")
t = open(path, encoding="utf-8").read()
if "mark_distance" in t:
    sys.exit("shell2x: done already")
old = t[t.index("\t\tmask = cairo_image_surface_create(CAIRO_FORMAT_A8, MENU_MARK_W, MENU_MARK_H);"):t.index("\t\tcairo_surface_mark_dirty(mask);\n")]
new = '''		int mw = MENU_MARK_W * 2, mh = MENU_MARK_H * 2;
		mask = cairo_image_surface_create(CAIRO_FORMAT_A8, mw, mh);
		unsigned char *d = cairo_image_surface_get_data(mask);
		(void)menu_mark; (void)mark_colour_at;
		for (int y = 0; y < mh; y++)
			for (int x = 0; x < mw; x++) {
				int n = 0;
				for (int k = 0; k < 64; k++)
					n += mark_distance((x + (k % 8 + .5f) / 8 - mw / 2.0f) * 44 / mw, (mh / 2.0f - y - (k / 8 + .5f) / 8) * 44 / mw) < 0;
				d[y * cairo_image_surface_get_stride(mask) + x] = (unsigned char)(n * 255 / 64);
			}
		cairo_surface_set_device_scale(mask, 2, 2);
'''
assert "menu_mark[y]" in old
t = t.replace(old, new).replace('#include "menu-mark.h"\n', '#include "menu-mark.h"\n#include "mark.h"\n', 1)
# The menu bar's and the Dock's space, which the shell states in its own points and g4-wm takes as the screen's pixels:
# doubled, or a panel and a zoomed window begin in the middle of the bar. (At 1x, a G4's own, both are the same.)
strut = '\tXChangeProperty(dpy, x, atom("_NET_WM_STRUT"), XA_CARDINAL, 32,'
assert t.count(strut) == 1
t = t.replace(strut, "\tfor (int k = 0; k < 12; k++)\n\t\ts[k] *= 2;\n" + strut)
open(path, "w", encoding="utf-8").write(t)
print("shell2x: the menu bar's G4 at 2x, and the bar's and the Dock's space")
