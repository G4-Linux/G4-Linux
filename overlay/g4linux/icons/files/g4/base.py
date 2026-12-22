#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""G4 Linux's icons: the grid, the palette and the first drawings, on 64 units, with their own at 32, 24 and 16
pixels. draw.py runs them all."""
import math, os
HERE = os.path.dirname(os.path.abspath(__file__))
PAUA = ["#19b394", "#1583d8", "#6a4fd6"]
#        tile, top and bottom        the object's own colour, deeper, pale; for Dark
APPS = {"files":    ("#1fbcab", "#0c8f92", "#12a096", "#0b7a7c", "#a9e3dc", "#35cdbb"),
        "browser":  ("#4a6cf0", "#2f45cc", "#3b58e0", "#2a3fb4", "#bccaff", "#7f98ff"),
        "mail":     ("#45b864", "#208a49", "#2a9d53", "#1b7a3e", "#b4e3c0", "#54cc78"),
        "photos":   ("#35bdf0", "#1490d2", "#1c9fdf", "#0f74b3", "#b9e6fa", "#4fc6f5"),
        "music":    ("#ffbf3d", "#f59412", "#f59f1c", "#ee8a10", "#ffe0a3", "#ffb93a"),
        "settings": ("#9a72ea", "#6d45c4", "#7f56d8", "#5c38ab", "#d6c6f7", "#a988f2"),
        "terminal": ("#61748f", "#3f4e66", "#46566f", "#2e3b50", "#c3cdda", "#93a6c2"),
        "calendar": ("#ee5177", "#c92a55", "#d93a63", "#a92045", "#f8c0cf", "#f76d8f")}
INK = "#1b1c20"

def tile_path(x, y, s, e, k=.36):
    X, Y = x + s, y + s; h = e * k
    return (f"M{x+e:g} {y:g}H{X-e:g}C{X-h:g} {y:g} {X:g} {y+h:g} {X:g} {y+e:g}V{Y-e:g}C{X:g} {Y-h:g} {X-h:g} {Y:g} {X-e:g} {Y:g}"
            f"H{x+e:g}C{x+h:g} {Y:g} {x:g} {Y-h:g} {x:g} {Y-e:g}V{y+e:g}C{x:g} {y+h:g} {x+h:g} {y:g} {x+e:g} {y:g}Z")
def lg(i, stops, x1, y1, x2, y2):
    n = len(stops) - 1
    return (f'<linearGradient id="{i}" x1="{x1:g}" y1="{y1:g}" x2="{x2:g}" y2="{y2:g}" gradientUnits="userSpaceOnUse">'
            + "".join(f'<stop offset="{j/n:g}" stop-color="{c}"/>' for j, c in enumerate(stops)) + "</linearGradient>")
def g4(cx, cy, h, t):
    """The mark's letters: a square-shouldered G with its bar, a 4 with one straight diagonal."""
    wg, w4, gap = h * .80, h * .84, h * .12; x = cx - (wg + w4 + gap) / 2; y = cy - h / 2; r = h * .30; ri = max(.5, r - t * .8)
    X, Y, mid, lip = x + wg, y + h, y + h * .5, y + h * .335
    a = lambda r, sw, px, py: f"A{r:.2f} {r:.2f} 0 0 {sw} {px:.2f} {py:.2f}"
    G = (f"M{X:.2f} {lip:.2f}V{y+r:.2f}{a(r,0,X-r,y)}H{x+r:.2f}{a(r,0,x,y+r)}V{Y-r:.2f}{a(r,0,x+r,Y)}H{X-r:.2f}{a(r,0,X,Y-r)}V{mid:.2f}H{x+wg*.5:.2f}V{mid+t*.92:.2f}H{X-t:.2f}V{Y-t-ri:.2f}"
         f"{a(ri,1,X-t-ri,Y-t)}H{x+t+ri:.2f}{a(ri,1,x+t,Y-t-ri)}V{y+t+ri:.2f}{a(ri,1,x+t+ri,y+t)}H{X-t-ri:.2f}{a(ri,1,X-t,y+t+ri)}V{lip:.2f}Z")
    A = X + gap; st = A + w4 - t * 1.55; bt = y + h * .60; bb = bt + t * .95; sl = (bt - y) / (st - A - t * .15); k = t * math.sqrt(1 + sl * sl) / sl; ty = y + (k + t * .05) * sl
    F = f"M{st-t*.1:.2f} {y:.2f}H{st+t:.2f}V{bt:.2f}H{A+w4:.2f}V{bb:.2f}H{st+t:.2f}V{Y:.2f}H{st:.2f}V{bb:.2f}H{A:.2f}V{bt-t*.1:.2f}Z"
    if bt - ty > 1: F += f"M{st:.2f} {ty:.2f}V{bt:.2f}H{st-(bt-ty)/sl:.2f}Z"
    return G + F
LAND = [[(114,-22),(114,-34),(124,-33),(131,-31),(140,-38),(149,-38),(153,-29),(146,-18),(142,-11),(139,-17),(131,-12),(122,-18)],
        [(173,-34),(178,-38),(175,-41.5),(173,-39)], [(173,-41),(174,-42),(167.5,-47),(167,-45)], [(131,-1),(145,-4),(150,-10),(138,-8)],
        [(98,24),(100,12),(104,9),(109,13),(108,22),(121,29),(119,38),(130,43),(140,55),(100,60),(80,40)]]
def land(cx, cy, R, lon0=148, lat0=-14, tilt=16):
    out = []; f = math.radians(lat0); c, s = math.cos(math.radians(tilt)), math.sin(math.radians(tilt))
    for p in LAND:
        q = []
        for i, a in enumerate(p):
            b = p[(i + 1) % len(p)]
            for t in (0, .33, .67):
                lo, la = math.radians(a[0] + (b[0] - a[0]) * t - lon0), math.radians(a[1] + (b[1] - a[1]) * t)
                x = math.cos(la) * math.sin(lo); y = math.cos(f) * math.sin(la) - math.sin(f) * math.cos(la) * math.cos(lo)
                z = math.sin(f) * math.sin(la) + math.cos(f) * math.cos(la) * math.cos(lo)
                if z < 0: n = math.hypot(x, y) or 1; x, y = x / n, y / n
                q.append((cx + R * (x * c + y * s), cy - R * (y * c - x * s)))
        out.append("M" + "L".join(f"{x:.2f} {y:.2f}" for x, y in q) + "Z")
    return "".join(out)
def gear(cx, cy, R, r, n=8, rot=0):
    p = []
    for i in range(n):
        a = 2 * math.pi * i / n + rot
        for d, q in ((-.27, r), (-.17, R), (.17, R), (.27, r)): p.append((cx + q * math.sin(a + d * 2 * math.pi / 8 * 8 / n * 1.0), cy - q * math.cos(a + d * 2 * math.pi / 8 * 8 / n)))
    return "M" + "L".join(f"{x:.2f} {y:.2f}" for x, y in p) + "Z"

class Pal:
    def __init__(s, fam, app):
        t0, t1, c, d, p, b = APPS[app]; s.fam = fam; s.c = c
        if fam == "colour":  s.t0, s.t1, s.m, s.m2, s.cut, s.deep = t0, t1, "#ffffff", p, c, d; s.arm = "#ffffff"
        elif fam == "light": s.t0, s.t1, s.m, s.m2, s.cut, s.deep = "#ffffff", "#eceff3", c, d, "#ffffff", d; s.arm = "#5a616c"
        else:                s.t0, s.t1, s.m, s.m2, s.cut, s.deep = "#33363d", "#23252a", b, c, "#2a2c32", c; s.arm = "#e6e9ee"

# ---- the large drawings, on 64 units: the object, and whether a soft shadow goes under it
def folder(P, x=12.5, y=16, w=39, h=32, front=None):
    X, Y = x + w, y + h; b = y + 9.5; q = 4.2
    return (f'<path fill="{P.m2}" d="M{x+q} {y+4}H{x+w*.47}C{x+w*.53} {y+4} {x+w*.53} {y} {x+w*.60} {y}H{X-q}Q{X} {y} {X} {y+q}V{Y-8}H{x}V{y+4+q}Q{x} {y+4} {x+q} {y+4}Z"/>'
            f'<rect x="{x}" y="{b}" width="{w}" height="{Y-b}" rx="{q}" fill="{front or P.m}"/>')
def files(P): return folder(P), ""
def files_g4(P):
    if P.fam == "colour": return f'<path fill="#fff" fill-rule="evenodd" d="{g4(32,32,22.5,5.1)}"/>', ""
    return f'<path fill="url(#pa)" fill-rule="evenodd" d="{g4(32,32,22.5,5.1)}"/>', lg("pa", PAUA if P.fam == "light" else ["#3fd9b8", "#4aa8ff", "#a48bff"], 13, 21, 51, 43)
def files_both(P):
    return folder(P) + f'<path fill="{P.cut if P.fam != "light-dark" else "#23252a"}" fill-rule="evenodd" d="{g4(32,36.8,12.6,3.0)}"/>', ""
def browser(P):
    cx, cy, R = 31, 28.2, 13.6; q = 18; a = math.radians(24); x1, y1 = cx + q * math.sin(a), cy - q * math.cos(a); x2, y2 = cx - q * math.sin(a), cy + q * math.cos(a)
    stand = P.m if P.fam == "colour" else P.arm; sea = {"colour": "#ffffff", "light": P.m, "light-dark": P.m}[P.fam]; ld = {"colour": P.cut, "light": "#ffffff", "light-dark": "#23252a"}[P.fam]
    return (f'<path d="M{x1:.2f} {y1:.2f}A{q} {q} 0 0 1 {x2:.2f} {y2:.2f}" fill="none" stroke="{stand}" stroke-width="3.2" stroke-linecap="round"/><path d="M{cx} {cy+q}V51" stroke="{stand}" stroke-width="3.6"/>'
            f'<rect x="{cx-10.5}" y="49.4" width="21" height="3.8" rx="1.9" fill="{stand}"/><circle cx="{cx}" cy="{cy}" r="{R}" fill="{sea}"/>'
            f'<path clip-path="url(#ball)" d="{land(cx,cy,R)}" fill="{ld}" stroke="{ld}" stroke-width=".9" stroke-linejoin="round"/>'), f'<clipPath id="ball"><circle cx="{cx}" cy="{cy}" r="{R}"/></clipPath>'
def mail(P):
    x, y, w, h = 12, 19, 40, 27; X = x + w
    flap = f"M{x+1.2} {y+2.2}L28.4 {y+15.6}Q32 {y+18.4} 35.6 {y+15.6}L{X-1.2} {y+2.2}"
    c = {"colour": P.c, "light": "#ffffff", "light-dark": "#23252a"}[P.fam]
    return (f'<g clip-path="url(#env)"><rect x="{x}" y="{y}" width="{w}" height="{h}" fill="{P.m}"/><path d="{flap}V{y-2}H{x}Z" fill="{P.m2}"/>'
            f'<path d="{flap}" fill="none" stroke="{c}" stroke-width="2.2" stroke-linejoin="round"/></g>'), f'<clipPath id="env"><rect x="{x}" y="{y}" width="{w}" height="{h}" rx="4.6"/></clipPath>'
def photos(P):
    fr = "#ffffff" if P.fam != "light" else P.m; bk = P.m2 if P.fam != "light-dark" else P.c
    sky, hill, sun = {"colour": ("#cdeefc", "#1482bd", "#ffb52e"), "light": ("#dff4fd", "#0f74b3", "#ffb52e"), "light-dark": ("#cdeefc", "#1482bd", "#ffb52e")}[P.fam]
    return (f'<rect x="13.5" y="17.5" width="35" height="28" rx="4" fill="{bk}" transform="rotate(11 32 32)"/><g transform="rotate(-4 32 33)"><rect x="13" y="18.5" width="37" height="29" rx="4" fill="{fr}"/>'
            f'<g clip-path="url(#pic)"><rect x="16" y="21.5" width="31" height="23" fill="{sky}"/><circle cx="39.6" cy="28" r="3.1" fill="{sun}"/><path d="M14 45V40L25.4 28.6Q26.6 27.4 27.8 28.6L35.2 36.4 37.6 34.2Q38.8 33.1 40 34.2L49 42.6V45Z" fill="{hill}"/></g></g>'), '<clipPath id="pic"><rect x="16" y="21.5" width="31" height="23" rx="1.8"/></clipPath>'
def music(P):
    A = P.m2 if P.fam == 'light' else P.arm; cx, cy = 30, 33.2; disc = INK if P.fam != "light-dark" else "#0c0d0f"; ring = .22 if P.fam != "light-dark" else .30; lab = {"colour": "#e8503a", "light": P.m, "light-dark": P.m}[P.fam]; hole = {"colour": "#ffd27a", "light": "#ffffff", "light-dark": "#0c0d0f"}[P.fam]
    edge = f'<circle cx="{cx}" cy="{cy}" r="19.1" fill="none" stroke="#fff" stroke-opacity=".28" stroke-width=".8"/>' if P.fam == "light-dark" else ""
    return (f'<circle cx="{cx}" cy="{cy}" r="19.5" fill="{disc}"/>{edge}<g fill="none" stroke="#fff" stroke-opacity="{ring}" stroke-width="1"><circle cx="{cx}" cy="{cy}" r="15.9"/><circle cx="{cx}" cy="{cy}" r="12.4"/></g>'
            f'<circle cx="{cx}" cy="{cy}" r="7.4" fill="{lab}"/><circle cx="{cx}" cy="{cy}" r="1.7" fill="{hole}"/>'
            f'<path d="M50.4 15.4V33.6L44.6 42.4" fill="none" stroke="{A}" stroke-width="2.8" stroke-linecap="round" stroke-linejoin="round"/><path d="M45.6 40.8L42.8 45.2" stroke="{A}" stroke-width="5" stroke-linecap="round"/><circle cx="50.4" cy="15.4" r="4.2" fill="{A}"/>'), ""
def settings(P):
    return (f'<g mask="url(#hub)"><path d="{gear(32,32,18.2,13.6)}" fill="{P.m}" stroke="{P.m}" stroke-width="3.4" stroke-linejoin="round"/></g><circle cx="32" cy="32" r="3.6" fill="{P.m2}"/>',
            '<mask id="hub" maskUnits="userSpaceOnUse" x="0" y="0" width="64" height="64"><rect width="64" height="64" fill="#fff"/><circle cx="32" cy="32" r="7.6" fill="#000"/></mask>')
def terminal(P):
    body = P.m if P.fam != "light-dark" else "#e6e9ee"; bar = {"colour": P.m2, "light": P.m2, "light-dark": P.m}[P.fam]; ch = {"colour": P.deep, "light": "#ffffff", "light-dark": "#2e3b50"}[P.fam]; cur = {"colour": "#14b88a", "light": "#3fd9a8", "light-dark": "#14a87e"}[P.fam]
    return (f'<g clip-path="url(#win)"><rect x="12" y="16" width="40" height="32.5" fill="{body}"/><rect x="12" y="16" width="40" height="7.6" fill="{bar}"/></g>'
            f'<path d="M19.6 30.2L25.8 36 19.6 41.8" fill="none" stroke="{ch}" stroke-width="3.8" stroke-linecap="round" stroke-linejoin="round"/><rect x="31.4" y="28.8" width="7.6" height="14.4" rx="1.6" fill="{cur}"/>'), '<clipPath id="win"><rect x="12" y="16" width="40" height="32.5" rx="5.6"/></clipPath>'
def calendar(P):
    x, y, w, h = 13.5, 16.5, 37, 34; cell = {"colour": P.m2, "light": "#ffffff", "light-dark": "#23252a"}[P.fam]; hot = {"colour": P.c, "light": "#ffc53d", "light-dark": "#ffffff"}[P.fam]; bar = {"colour": P.m2, "light": P.m2, "light-dark": P.m2}[P.fam]
    o = f'<g clip-path="url(#page)"><rect x="{x}" y="{y}" width="{w}" height="{h}" fill="{P.m}"/><rect x="{x}" y="{y}" width="{w}" height="8.6" fill="{bar}"/></g>'
    for i in range(8):
        c, r = i % 4, i // 4; o += f'<rect x="{18.1+c*7.5:g}" y="{30+r*8.6:g}" width="5.3" height="5.8" rx="1.5" fill="{hot if i == 6 else cell}"{"" if i == 6 or P.fam != "light" else " fill-opacity=" + chr(34) + ".85" + chr(34)}/>'
    ring = {"colour": "#ffffff", "light": P.arm, "light-dark": P.arm}[P.fam]
    for c in (22.6, 41.4): o += f'<rect x="{c-1.8}" y="12.2" width="3.6" height="8.4" rx="1.8" fill="{ring}"/>'
    return o, f'<clipPath id="page"><rect x="{x}" y="{y}" width="{w}" height="{h}" rx="5.2"/></clipPath>'

# ---- the small drawings: n pixels, everything on whole pixels
R = lambda x, y, w, h, f, r=0: f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" fill="{f}"' + (f' rx="{r:g}"' if r else "") + "/>"
def sfolder(P, n):
    x, y, w, h, t, b = {16: (3, 4, 10, 8, 1, 3), 24: (4, 6, 16, 12, 2, 4), 32: (6, 8, 20, 16, 2, 5)}[n]; r = {16: 1, 24: 2, 32: 2}[n]
    return R(x, y + t, w, h - t, P.m2, r) + R(x + w // 2, y, w - w // 2, h // 2, P.m2, r) + R(x, y + b, w, h - b, P.m, r)
PIX = {5: (["111", "100", "101", "101", "111"], ["101", "101", "111", "001", "001"]), 7: (["1111", "1000", "1000", "1011", "1001", "1001", "1111"], ["1001", "1001", "1001", "1111", "0001", "0001", "0001"])}
def pixels(rows, x, y, s, f): return f'<path fill="{f}" d="' + "".join(f"M{x+i*s} {y+j*s}h{s}v{s}h-{s}z" for j, r in enumerate(rows) for i, c in enumerate(r) if c == "1") + '"/>'
def small(name, P, n):
    d = ""; u = n / 32; c = n / 2
    if name == "files": o = sfolder(P, n)
    elif name == "files-g4":
        f = "#fff" if P.fam == "colour" else "url(#pa)"; d = "" if P.fam == "colour" else lg("pa", PAUA if P.fam == "light" else ["#3fd9b8", "#4aa8ff", "#a48bff"], n * .15, n * .3, n * .85, n * .7)
        if n == 16: o = pixels(PIX[7][0], 3, 4, 1, f).replace("7", "7") + pixels(PIX[7][1], 9, 4, 1, f)
        else: o = f'<path fill="{f}" fill-rule="evenodd" d="{g4(c, c, 10 if n == 24 else 14, 2.5 if n == 24 else 3.4)}"/>'
    elif name == "files-both":
        k = P.cut if P.fam != "light-dark" else "#23252a"
        if n == 16: o = R(2, 3, 12, 10, P.m2, 1) + R(2, 5, 12, 8, P.m, 1) + pixels(PIX[5][0], 4, 7, 1, k) + pixels(PIX[5][1], 9, 7, 1, k)
        elif n == 24: o = R(3, 6, 18, 12, P.m2, 2) + R(12, 4, 9, 6, P.m2, 2) + R(3, 8, 18, 12, P.m, 2) + pixels(PIX[7][0], 7, 11, 1, k) + pixels(PIX[7][1], 13, 11, 1, k)
        else: o = R(5, 8, 22, 16, P.m2, 2) + R(16, 6, 11, 8, P.m2, 2) + R(5, 11, 22, 15, P.m, 2) + f'<path fill="{k}" fill-rule="evenodd" d="{g4(16, 18.5, 9, 2.2)}"/>'
    elif name == "browser":
        st = P.m if P.fam == "colour" else P.arm; sea = P.m; ld = {"colour": P.cut, "light": "#fff", "light-dark": "#23252a"}[P.fam]
        cx, cy, r, q, w, by, bw = {16: (7, 7, 3.2, 5.2, 1.1, 13, 6), 24: (11, 10.5, 4.9, 7.4, 1.5, 19, 8), 32: (15.5, 14, 7, 9.4, 2, 25, 12)}[n]; a = math.radians(24)
        o = (f'<path d="M{cx+q*math.sin(a):.2f} {cy-q*math.cos(a):.2f}A{q} {q} 0 0 1 {cx-q*math.sin(a):.2f} {cy+q*math.cos(a):.2f}" fill="none" stroke="{st}" stroke-width="{w}" stroke-linecap="round"/>' + R(cx - bw / 2, by - (1 if n == 16 else 0), bw, 1 if n == 16 else 2, st, 0 if n == 16 else 1)
             + (R(cx - w / 2, cy + q, w, by - cy - q + 1, st) if n > 16 else "") + f'<circle cx="{cx}" cy="{cy}" r="{r}" fill="{sea}"/>'
             + (f'<path clip-path="url(#ball)" d="{land(cx, cy, r)}" fill="{ld}" stroke="{ld}" stroke-width=".4"/>' if n == 32 else ""))
        d = f'<clipPath id="ball"><circle cx="{cx}" cy="{cy}" r="{r}"/></clipPath>'
    elif name == "mail":
        x, y, w, h = {16: (3, 4, 10, 8), 24: (4, 6, 16, 12), 32: (6, 9, 20, 14)}[n]; k = {"colour": P.c, "light": "#ffffff", "light-dark": "#23252a"}[P.fam]; t = y + h * .62
        o = f'<g clip-path="url(#e)">{R(x, y, w, h, P.m)}<path d="M{x} {y}H{x+w}V{y+1}L{c} {t}L{x} {y+1}Z" fill="{P.m2}"/><path d="M{x} {y+.8}L{c} {t}L{x+w} {y+.8}" fill="none" stroke="{k}" stroke-width="{ {16: 1.1, 24: 1.4, 32: 1.7}[n]}"/></g>'
        d = f'<clipPath id="e"><rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{ {16: 1, 24: 2, 32: 2.5}[n]}"/></clipPath>'
    elif name == "photos":
        x, y, w, h = {16: (3, 4, 10, 8), 24: (4, 6, 16, 12), 32: (6, 8, 20, 16)}[n]; b = {16: 1, 24: 1, 32: 2}[n]; fr = "#fff" if P.fam != "light" else P.m; bk = P.m2 if P.fam != "light-dark" else P.c
        X, Y, W, H = x + b, y + b, w - 2 * b, h - 2 * b
        o = ("" if n == 16 else f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="2" fill="{bk}" transform="rotate(12 {c} {c})"/>') + R(x, y, w, h, fr, 1 if n == 16 else 2) + R(X, Y, W, H, "#d6f1fc") + f'<path d="M{X} {Y+H}V{Y+H*.75:.2f}L{X+W*.36:.2f} {Y+H*.3:.2f}L{X+W*.62:.2f} {Y+H*.7:.2f}L{X+W*.75:.2f} {Y+H*.55:.2f}L{X+W} {Y+H*.85:.2f}V{Y+H}Z" fill="#0f7cba"/><circle cx="{X+W*.76:.2f}" cy="{Y+H*.27:.2f}" r="{max(1, 1.8*u):.2f}" fill="#ffab1a"/>'
    elif name == "music":
        disc = INK if P.fam != "light-dark" else "#0c0d0f"; lab = {"colour": "#e8503a"}.get(P.fam, P.m); r, l, h = {16: (5.5, 2.2, .7), 24: (8, 3.1, 1), 32: (10.5, 4.1, 1.1)}[n]; q = {16: 7.5, 24: 11, 32: 15}[n]; qy = {16: 8.5, 24: 12.5, 32: 16.5}[n]
        o = f'<circle cx="{q}" cy="{qy}" r="{r}" fill="{disc}"/>' + (f'<circle cx="{q}" cy="{qy}" r="{r-.4}" fill="none" stroke="#fff" stroke-opacity=".3" stroke-width=".8"/>' if P.fam == "light-dark" else "") + (f'<circle cx="{q}" cy="{qy}" r="{(r+l)/2+.3:.2f}" fill="none" stroke="#fff" stroke-opacity=".28"/>' if n > 16 else "") + f'<circle cx="{q}" cy="{qy}" r="{l}" fill="{lab}"/><circle cx="{q}" cy="{qy}" r="{h}" fill="{"#ffe2a6" if P.fam == "colour" else "#fff" if P.fam == "light" else "#0c0d0f"}"/>'
        A = P.m2 if P.fam == "light" else P.arm
        ax, ay, by_, ex, ey, w, k = {16: (13, 3.5, 8, 11.3, 11, 1.2, 1.3), 24: (19.5, 5.5, 12.5, 17, 16.5, 1.6, 1.9), 32: (26, 7.5, 17, 22.8, 22, 2, 2.5)}[n]
        o += f'<path d="M{ax} {ay}V{by_}L{ex} {ey}" fill="none" stroke="{A}" stroke-width="{w}" stroke-linecap="round" stroke-linejoin="round"/><circle cx="{ax}" cy="{ay}" r="{k}" fill="{A}"/>'
    elif name == "settings":
        Rr, r, s, h = {16: (4.7, 3.4, 1, 1.8), 24: (7.1, 5.2, 1.4, 2.8), 32: (9.6, 7.1, 1.8, 3.9)}[n]
        o = f'<g mask="url(#hub)"><path d="{gear(c, c, Rr, r)}" fill="{P.m}" stroke="{P.m}" stroke-width="{s}" stroke-linejoin="round"/></g>'; d = f'<mask id="hub" maskUnits="userSpaceOnUse" x="0" y="0" width="{n}" height="{n}"><rect width="{n}" height="{n}" fill="#fff"/><circle cx="{c}" cy="{c}" r="{h}" fill="#000"/></mask>'
    elif name == "terminal":
        x, y, w, h, b = {16: (3, 4, 10, 9, 2), 24: (4, 5, 16, 14, 3), 32: (6, 7, 20, 18, 4)}[n]; body = P.m if P.fam != "light-dark" else "#e6e9ee"; bar = {"colour": P.m2, "light": P.m2, "light-dark": P.m}[P.fam]; ch = {"colour": P.deep, "light": "#fff", "light-dark": "#2e3b50"}[P.fam]; cur = {"colour": "#14b88a", "light": "#3fd9a8", "light-dark": "#14a87e"}[P.fam]
        cx_, cy_, k, sw, rx_, rw, rh = {16: (5, 9.5, 1.6, 1.3, 9, 2, 4), 24: (7.5, 13.5, 2.6, 1.9, 13, 3, 6), 32: (10, 18, 3, 2.3, 16, 4, 8)}[n]
        o = f'<g clip-path="url(#w)">{R(x, y, w, h, body)}{R(x, y, w, b, bar)}</g><path d="M{cx_} {cy_-k}L{cx_+k*1.1:.2f} {cy_}L{cx_} {cy_+k}" fill="none" stroke="{ch}" stroke-width="{sw}" stroke-linecap="round" stroke-linejoin="round"/>' + R(rx_, cy_ - rh / 2 - (.5 if n < 32 else 0), rw, rh, cur)
        if n == 16: o = o[:o.index("<path d=\"M5 ")] + pixels(["110", "011", "110"], 4, 8, 1, ch) + R(9, 7, 2, 5, cur)
        d = f'<clipPath id="w"><rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{ {16: 1.5, 24: 2.5, 32: 3}[n]}"/></clipPath>'
    elif name == "calendar":
        x, y, w, h, b = {16: (3, 4, 10, 9, 2), 24: (4, 6, 16, 14, 3), 32: (6, 8, 20, 18, 4)}[n]; cell = {"colour": P.m2, "light": "#fff", "light-dark": "#23252a"}[P.fam]; hot = {"colour": P.c, "light": "#ffc53d", "light-dark": "#fff"}[P.fam]; ring = {"colour": "#fff"}.get(P.fam, P.arm)
        o = f'<g clip-path="url(#g)">{R(x, y, w, h, P.m)}{R(x, y, w, b, P.m2)}</g>'; d = f'<clipPath id="g"><rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{ {16: 1.5, 24: 2.5, 32: 3}[n]}"/></clipPath>'
        s, gp, x0, y0, cols = {16: (2, 1, 4, 7, 3), 24: (3, 1, 7, 11, 3), 32: (4, 2, 8, 14, 3)}[n]
        for i in range(cols * 2): o += R(x0 + (i % cols) * (s + gp), y0 + (i // cols) * (s + gp + 0), s, s, hot if i == cols * 2 - 2 else cell)
        for q, w_ in {16: ((5, 1), (10, 1)), 24: ((7, 2), (15, 2)), 32: ((10, 2), (20, 2))}[n]: o += R(q, y - (1 if n == 16 else 2), w_, {16: 2, 24: 4, 32: 4}[n], ring, 0 if n == 16 else 1)
    return o, d

BIG = {"files": files, "files-g4": files_g4, "files-both": files_both, "browser": browser, "mail": mail, "photos": photos, "music": music, "settings": settings, "terminal": terminal, "calendar": calendar}
def write(out, name):
    """Browser, Mail, Music, Settings, Terminal and Calendar: out/NAME.svg, and its own drawing at 32, 24 and 16."""
    P = Pal("colour", name)
    for n in (0, 32, 24, 16):
        N = n or 64; o, d = small(name, P, n) if n else BIG[name](P); x, s, e = (1, n - 2, n * .27) if n else (4, 56, 17.5); shade = ""
        if not n:
            shade = f'<path d="{tile_path(4, 5.2, 56, 17.5)}" fill="#0b1220" opacity=".2" filter="url(#ts)"/>'
            d += '<filter id="ts" x="-20%" y="-20%" width="140%" height="140%"><feGaussianBlur stdDeviation="1.3"/></filter>'
        d += lg("t", [P.t0, P.t1], x, x, x, x + s)
        open(f"{out}/{name}{'-' + str(n) if n else ''}.svg", "w").write(f'<svg xmlns="http://www.w3.org/2000/svg" width="{N}" height="{N}" viewBox="0 0 {N} {N}"><defs>{d}</defs>{shade}<path d="{tile_path(x, x, s, e)}" fill="url(#t)"/>{o}</svg>\n')
