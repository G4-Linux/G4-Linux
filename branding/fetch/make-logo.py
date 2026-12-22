#!/usr/bin/env python3
"""Draw the fetch logo: G4 Linux's mark in paua's colours, teal to violet.

The letters (art/mark.svg) are drawn as a 24-pixel-tall bitmap and printed with half-block
characters, two pixels per terminal row, so curves stay smooth in 12 rows. The
colours run left to right in six steps, through fastfetch's $1..$6.

    python3 make-logo.py > g4-logo.txt                  # the logo fastfetch reads
    python3 make-logo.py --narrow > g4-logo-narrow.txt  # for 80-column terminals
    python3 make-logo.py --preview                      # in colour, in this terminal
"""
import importlib.util
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("mark", os.path.join(HERE, "..", "art", "make-mark.py"))
mark = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mark)

EDGES = list(mark.edges())
# How many columns each unit of the letters takes.
SCALE = 0.68 if "--narrow" in sys.argv else 1.0
WIDTH = round(mark.W * SCALE)


def inside(x, y):
    n = 0
    for (x0, y0), (x1, y1) in EDGES:
        if (y0 <= y) != (y1 <= y) and x < x0 + (y - y0) / (y1 - y0) * (x1 - x0):
            n += 1
    return n % 2


def colour(step):
    """The colour of step 0 to 5."""
    t = step / 5 * 2
    i = min(int(t), 1)
    a, b = ([int(c[k:k + 2], 16) for k in (1, 3, 5)] for c in mark.PAUA[i:i + 2])
    return [round(p + (q - p) * (t - i)) for p, q in zip(a, b)]


bitmap = [[inside((x + .5) / SCALE, y + .5) for x in range(WIDTH)] for y in range(mark.H)]
for y in range(0, mark.H, 2):
    line, last = "", None
    for x in range(WIDTH):
        a, b = bitmap[y][x], bitmap[y + 1][x]
        c = "█" if a and b else "▀" if a else "▄" if b else " "
        step = x * 6 // WIDTH
        if c != " " and step != last:
            line += "\x1b[38;2;%d;%d;%dm" % tuple(colour(step)) if "--preview" in sys.argv else "$%d" % (step + 1)
            last = step
        line += c
    print(line.rstrip() + ("\x1b[0m" if "--preview" in sys.argv else ""))
