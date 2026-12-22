#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Everything drawn from G4 Linux's mark, made from its one drawing (mark.svg).

    python3 branding/art/make-mark.py          write every form of it
    python3 branding/art/make-mark.py --check  say whether they are up to date

The outline becomes straight edges for the programs that draw it themselves (the boot
screen, the welcome film, the Glass G4 screen saver), and coloured SVGs for the rest.
The menu bar's and the smallest favicon's are set by hand, pixel by pixel (MENU, TINY):
no renderer keeps them even at that size. Needs only Python; make-mark.sh, in the VM,
turns the SVGs into PNGs.
"""
import math
import os
import re
import sys

ART = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(ART, "..", "..")
W, H = 44, 24
# Paua: teal, blue, violet. On dark, and (deeper) on light and for tiles.
PAUA = ("#1fc1a0", "#1e8fe8", "#7c5ce8")
PAUA_DEEP = ("#19b394", "#1583d8", "#6a4fd6")

# One character a pixel: '.' empty, '#' full, a digit that many tenths.
MENU = """
.7#######7........9###..
7#########7......5####..
###########.....1#####..
###5...5###.....7#####..
###............3######..
###............9##6###..
###...#####...5##91###..
###...#####..1###4.###..
###...#####..7##8..###..
###.....###..###########
###5...5###..###########
###########..###########
7#########7........###..
.7#######7.........###..
""".split()
TINY = """
4####4....6##.
######...4###.
##......2####.
##......8#6##.
##.###.6#8.##.
##.###.#######
##..##.#######
######.....##.
4####4.....##.
""".split()


def shade(c):
    return 0 if c == "." else 255 if c == "#" else round(int(c) * 25.5)


def paths():
    with open(os.path.join(ART, "mark.svg"), encoding="utf-8") as f:
        return re.findall(r' d="([^"]+)"', f.read())


def contours(d, step=6):
    """The path's outlines as points; an arc becomes a point every STEP degrees."""
    out, cur, x, y = [], None, 0, 0
    for c, args in re.findall(r"([MLHVAZ])([^MLHVAZ]*)", d):
        a = [float(v) for v in re.findall(r"-?[\d.]+", args)]
        if c == "Z":
            continue
        if c == "M":
            cur = []
            out.append(cur)
        if c == "A":                    # (circles only, and never more than half of one)
            r, sweep, x1, y1 = a[0], a[4], a[5], a[6]
            mx, my, half = (x + x1) / 2, (y + y1) / 2, math.hypot(x1 - x, y1 - y) / 2
            h = math.sqrt(max(0, r * r - half * half)) * (1 if sweep else -1)
            cx, cy = mx - h * (y1 - y) / (2 * half), my + h * (x1 - x) / (2 * half)
            a0, a1 = math.atan2(y - cy, x - cx), math.atan2(y1 - cy, x1 - cx)
            turn = (a1 - a0) % (2 * math.pi) if sweep else -((a0 - a1) % (2 * math.pi))
            n = max(1, math.ceil(abs(math.degrees(turn)) / step))
            cur += [(cx + r * math.cos(a0 + turn * i / n), cy + r * math.sin(a0 + turn * i / n)) for i in range(1, n)]
            x, y = x1, y1
        elif c == "H":
            x = a[0]
        elif c == "V":
            y = a[0]
        else:
            x, y = a
        cur.append((x, y))
    return out


def edges():
    for d in paths():
        for c in contours(d):
            yield from zip(c, c[1:] + c[:1])


NOTE = "made by branding/art/make-mark.py from mark.svg: change it there"


def edges_h():
    rows = "".join("\t{%.3ff, %.3ff, %.3ff, %.3ff},\n" % (*a, *b) for a, b in edges())
    return ("/* SPDX-License-Identifier: GPL-2.0-or-later */\n/* G4 Linux's mark, %s.\n"
            " * Its outline as straight edges {x0, y0, x1, y1}, y down, in a box %d by %d; the 4 starts at x = 24. */\n"
            "#define MARK_W %d.0\n#define MARK_H %d.0\nstatic const float MARK_EDGES[][4] = {\n%s};\n" % (NOTE, W, H, W, H, rows))


DISTANCE = r"""/* SPDX-License-Identifier: GPL-2.0-or-later */
/* G4 Linux's mark, @NOTE@.
 * As distances from its outline, negative inside, in units (the letters 24 tall and 44 wide), centred, y up:
 * for drawing it at any size, bevelled, or cut into glass. And paua's colours, across it. */
static float mark_box(float x, float y, float x0, float y0, float x1, float y1)
{
	float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2, hy = (y1 - y0) / 2;
	float dx = fabsf(x - cx) - hx, dy = fabsf(y - cy) - hy;
	float ox = fmaxf(dx, 0), oy = fmaxf(dy, 0);
	return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(dx, dy), 0);
}

static float mark_g(float x, float y)
{
	float ring = fmaxf(mark_box(x, y, 8, 8, 12, 16) - 8, 3 - mark_box(x, y, 8, 8, 12, 16));
	float mouth = mark_box(x, y, 7.5f, 7.2f, 25, 11.2f);
	float bar = mark_box(x, y, 10.4f, 11.2f, 20, 15.6f);
	return fminf(fmaxf(ring, -mouth), bar);
}

static float mark_4(float x, float y)
{
	float stem = mark_box(x, y, 12, 0, 17, 24), bar = mark_box(x, y, 0, 14.2f, 20, 19);
	/* The slope: 4.5 thick, between its outer edge and the counter's. */
	float in = (x - 11.2f) * .79935f + y * .60086f;
	bar = fmaxf(bar, -in);                  /* (its tip is cut by the slope) */
	float slope = fmaxf(fmaxf(-in, in - 4.5f), fmaxf(fmaxf(-y, -x), fmaxf(y - 19, x - 17)));
	return fminf(fminf(stem, bar), slope);
}

static float mark_distance(float X, float Y)
{
	float x = X + 22, y = 12 - Y;
	return fminf(mark_g(x, y), mark_4(x - 24, y));
}

/* Teal, blue, violet: the colour (0 to 255) at X, -22 to 22. */
static void mark_colour_at(float X, float c[3])
{
	static const float paua[3][3] = {@PAUA@};
	float t = fminf(fmaxf((X + 22) / 44, 0), 1) * 2;
	int i = t >= 1;
	for (int k = 0; k < 3; k++)
		c[k] = paua[i][k] + (paua[i + 1][k] - paua[i][k]) * (t - i);
}
"""


def distance_h():
    paua = ", ".join("{%d, %d, %d}" % tuple(int(c[i:i + 2], 16) for i in (1, 3, 5)) for c in PAUA)
    return DISTANCE.replace("@NOTE@", NOTE).replace("@PAUA@", paua)


def menu_h():
    rows = "".join("\t{" + ", ".join("%3d" % shade(c) for c in r) + "},\n" for r in MENU)
    return ("/* SPDX-License-Identifier: GPL-2.0-or-later */\n/* The menu bar's G4, %s.\n"
            " * How much of each pixel it covers, 0 to 255; the shell gives it its colour. */\n"
            "#define MENU_MARK_W %d\n#define MENU_MARK_H %d\n"
            "static const unsigned char menu_mark[MENU_MARK_H][MENU_MARK_W] = {\n%s};\n" % (NOTE, len(MENU[0]), len(MENU), rows))


def gradient(name, stops, x0, y0, x1, y1):
    s = "".join('<stop offset="%g" stop-color="%s"/>' % (i / (len(stops) - 1), c) for i, c in enumerate(stops))
    return ('<linearGradient id="%s" gradientUnits="userSpaceOnUse" x1="%g" y1="%g" x2="%g" y2="%g">%s</linearGradient>'
            % (name, x0, y0, x1, y1, s))


def svg(box, body):
    return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="%s">\n<!-- G4 Linux\'s mark, %s. -->\n%s\n</svg>\n' % (box, NOTE, body)


def paua_svg(stops=PAUA):
    return svg("0 0 %d %d" % (W, H), "<defs>%s</defs>\n<path fill=\"url(#paua)\" d=\"%s\"/>"
               % (gradient("paua", stops, 0, 6, W, 18), "".join(paths())))


def start_here():
    return svg("0 0 48 48", "<defs>%s</defs>\n<path transform=\"translate(2 12)\" fill=\"url(#paua)\" d=\"%s\"/>"
               % (gradient("paua", PAUA_DEEP, 0, 6, W, 18), "".join(paths())))


def symbolic():
    return svg("0 0 16 16", "<path transform=\"translate(.8 4.07) scale(.32727)\" fill=\"#363636\" d=\"%s\"/>" % "".join(paths()))


def favicon():
    """On the paua tile: at 16 pixels the hand-set letters, each square a pixel; larger, or on a sharp screen, the outline."""
    runs = []
    for y, row in enumerate(TINY):
        for m in re.finditer(r"#+|[1-9]", row):
            o = "" if m[0][0] == "#" else ' opacity=".%s"' % m[0]
            runs.append('<path%s d="M%d %dh%dv1h-%dz"/>' % (o, 1 + m.start(), 4 + y, len(m[0]), len(m[0])))
    return svg("0 0 16 16", "<style>.big { display: none } @media (min-width: 17px), (min-resolution: 1.5dppx) "
               "{ .big { display: inline } .tiny { display: none } }</style>\n<defs>%s</defs>\n"
               "<rect width=\"16\" height=\"16\" rx=\"4\" fill=\"url(#paua)\"/>\n<g class=\"tiny\" fill=\"#fff\">%s</g>\n"
               "<path class=\"big\" transform=\"translate(1 4.182) scale(.31818)\" fill=\"#fff\" d=\"%s\"/>"
               % (gradient("paua", PAUA_DEEP, 0, 0, 16, 16), "".join(runs), "".join(paths())))


def tile():
    """The mark in white on the paua tile, at any size from 32 pixels up."""
    return svg("0 0 64 64", "<defs>%s</defs>\n<rect width=\"64\" height=\"64\" rx=\"16\" fill=\"url(#paua)\"/>\n"
               "<path transform=\"translate(9 19.455) scale(1.04545)\" fill=\"#fff\" d=\"%s\"/>"
               % (gradient("paua", PAUA_DEEP, 0, 0, 64, 64), "".join(paths())))


FILES = {
    "splash/mark.h": edges_h, "shell/mark.h": distance_h, "apps/savers/mark.h": distance_h, "shell/menu-mark.h": menu_h,
    "branding/art/mark-paua.svg": paua_svg, "branding/art/mark-tile.svg": tile, "branding/art/mark-favicon.svg": favicon,
    "overlay/g4linux/icons/files/g4-start-here.svg": start_here,
    "overlay/g4linux/icons/files/g4-start-here-symbolic.svg": symbolic,
}


def check_masks():
    """The hand-set letters are even: every corner alike, the G's left side its own mirror."""
    for m, g, t in ((MENU, 11, 3), (TINY, 6, 2)):
        G = [r[:g] for r in m]
        assert len({len(r) for r in m}) == 1
        assert [r[:t] for r in G] == [r[:t] for r in G][::-1], "the G's left side"
        assert G[:t] == G[::-1][:t], "the G's top and foot"
        assert all(r == r[::-1] for r in G[:t]), "the G's top, left to right"
        assert all(r[g] == "." for r in m), "clear space between the letters"
        assert all(len(r.rstrip(".")) == g for r in G[1:-1] if r[t + 1:].strip(".")), "the G's right side"


if __name__ == "__main__":
    check_masks()
    stale = 0
    for name, make in FILES.items():
        path, new = os.path.join(ROOT, name), make()
        old = open(path, encoding="utf-8").read() if os.path.exists(path) else None
        if old == new:
            continue
        stale += 1
        print(("out of date: " if "--check" in sys.argv else "wrote ") + name)
        if "--check" not in sys.argv:
            with open(path, "w", encoding="utf-8") as f:
                f.write(new)
    sys.exit(1 if stale and "--check" in sys.argv else 0)
