#!/usr/bin/env python3
"""Make a copy of g4-wm that draws its frames at twice the size, for the launch site's
2x screenshots (GTK draws the programs at 2x with GDK_SCALE=2; g4-wm's frames are in
fixed pixels). Run on a scratch copy of apps/wm, never on the tree:

    python3 wm2x.py ~/work/g4site/build/wm2x

Every length in the title bar doubles: its height, the edge, the corners, the traffic
lights, the title's type (13 -> 26 px) and the proxy icon (16 -> 32); and, for a program
whose own top row has the lights (the integrated frame), their corner and the row's height,
which the program gives in its logical pixels. Lines that are one pixel at 1x become two, so
the picture halved is the 1x frame."""
import re
import sys

d = sys.argv[1]


def edit(path, pairs, regex=False):
    with open(path) as f:
        t = f.read()
    for a, b in pairs:
        n = len(re.findall(a, t)) if regex else t.count(a)
        if not n:
            sys.exit("wm2x: %r not found in %s (g4-wm changed: update wm2x.py)" % (a, path))
        t = re.sub(a, b, t) if regex else t.replace(a, b)
    with open(path, "w") as f:
        f.write(t)


edit(d + "/wm.h", [
    (r"#define TITLE_H 26\b", "#define TITLE_H 52"),
    (r"#define BORDER 1\b", "#define BORDER 2"),
    (r"#define RADIUS 10\b", "#define RADIUS 20"),
    (r"#define BTN_D 12\b", "#define BTN_D 24"),
    (r"#define BTN_X0 15\b", "#define BTN_X0 30"),
    (r"#define BTN_PITCH 20\b", "#define BTN_PITCH 40"),
    (r"#define GRIP 6\b", "#define GRIP 12"),
    (r"#define GRIP_CORNER 18\b", "#define GRIP_CORNER 36"),
    (r"#define INTEGRATED_W 74\b", "#define INTEGRATED_W 148"),   # (the lights' corner, integrated)
], regex=True)

edit(d + "/frame.c", [
    ("set_absolute_size(title_font, 13 * PANGO_SCALE)", "set_absolute_size(title_font, 26 * PANGO_SCALE)"),
    # the traffic lights' rims and marks
    ("cairo_arc(cr, x, y, r - 0.75, 0, 2 * M_PI);", "cairo_arc(cr, x, y, r - 1.5, 0, 2 * M_PI);"),
    ("cairo_set_line_width(cr, 1.3);", "cairo_set_line_width(cr, 2.6);"),
    ("double d = 2.4;", "double d = 4.8;"),
    ("x - 3.2, y", "x - 6.4, y"), ("x + 3.2, y", "x + 6.4, y"),
    ("x - 3.1, y", "x - 6.2, y"), ("x + 3.1, y", "x + 6.2, y"),
    ("x, y - 3.1", "x, y - 6.2"), ("x, y + 3.1", "x, y + 6.2"),
    # the bar inside its one-pixel edge
    ("cairo_move_to(cr, 1, TITLE_H);\n\t\tcairo_line_to(cr, 1, r);\n\t\tcairo_arc(cr, r, r, r - 1, M_PI, 1.5 * M_PI);\n\t\tcairo_line_to(cr, w - r, 1);\n\t\tcairo_arc(cr, w - r, r, r - 1, 1.5 * M_PI, 2 * M_PI);\n\t\tcairo_line_to(cr, w - 1, TITLE_H);",
     "cairo_move_to(cr, 2, TITLE_H);\n\t\tcairo_line_to(cr, 2, r);\n\t\tcairo_arc(cr, r, r, r - 2, M_PI, 1.5 * M_PI);\n\t\tcairo_line_to(cr, w - r, 2);\n\t\tcairo_arc(cr, w - r, r, r - 2, 1.5 * M_PI, 2 * M_PI);\n\t\tcairo_line_to(cr, w - 2, TITLE_H);"),
    ("cairo_rectangle(cr, 1, 1, w - 2, TITLE_H - 1);", "cairo_rectangle(cr, 2, 2, w - 4, TITLE_H - 2);"),
    ("cairo_pattern_create_linear(0, 1, 0, TITLE_H - 1)", "cairo_pattern_create_linear(0, 2, 0, TITLE_H - 2)"),
    ("cairo_rectangle(cr, MAX(r, 1), 1, w - 2 * MAX(r, 1), 1);", "cairo_rectangle(cr, MAX(r, 2), 2, w - 2 * MAX(r, 2), 2);"),
    ("cairo_rectangle(cr, 1, TITLE_H - 1, w - 2, 1);", "cairo_rectangle(cr, 2, TITLE_H - 2, w - 4, 2);"),
    # the integrated frame's corner, inside its edge, as the bar's
    ("cairo_move_to(cr, 1, h);\n\t\tif (r > 1) {\n\t\t\tcairo_line_to(cr, 1, r);\n\t\t\tcairo_arc(cr, r, r, r - 1, M_PI, 1.5 * M_PI);\n\t\t} else {\n\t\t\tcairo_line_to(cr, 1, 1);\n\t\t}\n\t\tcairo_line_to(cr, w, 1);",
     "cairo_move_to(cr, 2, h);\n\t\tif (r > 2) {\n\t\t\tcairo_line_to(cr, 2, r);\n\t\t\tcairo_arc(cr, r, r, r - 2, M_PI, 1.5 * M_PI);\n\t\t} else {\n\t\t\tcairo_line_to(cr, 2, 2);\n\t\t}\n\t\tcairo_line_to(cr, w, 2);"),
    # the title and its icon
    ("int icon = c->icon ? 16 + 5 : 0;", "int icon = c->icon ? 32 + 10 : 0;"),
    ("BTN_D / 2 + 10, right = w - 10;", "BTN_D / 2 + 20, right = w - 20;"),
    ("int ty = (TITLE_H - 1 - logical.height) / 2 + 1;", "int ty = (TITLE_H - 2 - logical.height) / 2 + 2;"),
    ("(TITLE_H - 16) / 2", "(TITLE_H - 32) / 2"),
])

edit(d + "/client.c", [
    ("c->icon = client_icon(c, 16);", "c->icon = client_icon(c, 32);"),
    # (an integrated program says its top row's height in its own, logical, pixels: twice that on the 2x screen)
    ("c->row_h = 52;", "c->row_h = 104;"),
    ("c->row_h = r;", "c->row_h = 2 * r;"),
])
# The switcher (Command-Tab): its panel, icons, name and edges
edit(d + "/switcher.c", [
    (r"#define ICON 96\b", "#define ICON 192"),
    (r"#define CELL_PAD 12\b", "#define CELL_PAD 24"),
    (r"#define PAD 16\b", "#define PAD 32"),
    (r"#define LABEL_H 28\b", "#define LABEL_H 56"),
    (r"#define PANEL_R 18\b", "#define PANEL_R 36"),
    (r"set_absolute_size\(swr\.font, 13 \* PANGO_SCALE\)", "set_absolute_size(swr.font, 26 * PANGO_SCALE)"),
    (r"rounded\(cr, 0\.5, 0\.5, w - 1, h - 1, PANEL_R\)", "rounded(cr, 1, 1, w - 2, h - 2, PANEL_R)"),
    (r"rounded\(cr, 1\.5, 1\.5, w - 3, h - 3, PANEL_R - 1\)", "rounded(cr, 3, 3, w - 6, h - 6, PANEL_R - 2)"),
    (r"cairo_set_line_width\(cr, 1\);", "cairo_set_line_width(cr, 2);"),
    (r"rounded\(cr, c\.x \+ 2, c\.y \+ 2, c\.w - 4, c\.h - 4, 12\)", "rounded(cr, c.x + 4, c.y + 4, c.w - 8, c.h - 8, 24)"),
    (r"cairo_set_line_width\(cr, 1\.5\);", "cairo_set_line_width(cr, 3);"),
], regex=True)
print("wm2x: frames and the switcher at 2x in %s" % d)
