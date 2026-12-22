#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The Dock and desktop group in style 1: Photos (new scene and tile), Launchpad, Videos, App Store,
and the objects without a tile: folders (with Applications) and the Trash. -> svg/set/NAME[-32|-24|-16].svg"""
import importlib.util, os, math
H = os.environ["G4_ICONS_OUT"]; HERE = os.path.dirname(os.path.abspath(__file__))
_s = importlib.util.spec_from_file_location("mc", HERE + "/base.py"); mc = importlib.util.module_from_spec(_s); _s.loader.exec_module(mc)
R, lg, tile_path, pixels = mc.R, mc.lg, mc.tile_path, mc.pixels
OUT = H + "/set"; os.makedirs(OUT, exist_ok=True)
W = "#ffffff"
BLUR = '<filter id="ts" x="-20%" y="-20%" width="140%" height="140%"><feGaussianBlur stdDeviation="1.3"/></filter>'
def save(name, n, defs, body):
    open(f"{OUT}/{name}{'' if n == 64 else '-' + str(n)}.svg", "w").write(f'<svg xmlns="http://www.w3.org/2000/svg" width="{n}" height="{n}" viewBox="0 0 {n} {n}"><defs>{defs}</defs>{body}</svg>\n')
def tiled(name, stops, fn, diag=False):
    for n in (64, 32, 24, 16):
        body, d = fn(n)
        if n == 64: x, s, e = 4, 56, 17.5; sh = f'<path d="{tile_path(4, 5.2, 56, 17.5)}" fill="#0b1220" opacity=".2" filter="url(#ts)"/>'; d += BLUR
        else: x, s, e, sh = 1, n - 2, n * .27, ""
        save(name, n, d + lg("t", stops, x, x, x + s if diag else x, x + s), f'{sh}<path d="{tile_path(x, x, s, e)}" fill="url(#t)"/>{body}')
rect = lambda x, y, w, h, r, f, extra="": f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="{r:g}" fill="{f}" {extra}/>'
clip = lambda i, x, y, w, h, r: f'<clipPath id="{i}"><rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="{r:g}"/></clipPath>'

# Photos: two photographs; a low sun over the sea and a dark headland. Lime tile.
def photos(n):
    def scene(x, y, w, h, i):
        hz = y + h * .62
        return (f'<g clip-path="url(#{i})">{rect(x, y, w, h, 0, "#ffd9a8")}<circle cx="{x+w*.40:g}" cy="{hz:g}" r="{h*.29:g}" fill="#ff7a4d"/>{rect(x, hz, w, h, 0, "#28637f")}'
                f'<path d="M{x+w:g} {y+h*.26:g}C{x+w*.84:g} {y+h*.28:g} {x+w*.78:g} {y+h*.5:g} {x+w*.60:g} {hz+h*.10:g}H{x+w:g}Z" fill="#173f4f"/></g>')
    if n == 64:
        return (rect(13.5, 17.5, 35, 28, 4, "#e2f0b4", 'transform="rotate(11 32 32)"') + '<g transform="rotate(-4 32 33)">' + rect(13, 18.5, 37, 29, 4, W) + scene(16, 21.5, 31, 23, "p") + "</g>", clip("p", 16, 21.5, 31, 23, 1.8))
    x, y, w, h, b = {32: (6, 8, 20, 16, 2), 24: (4, 6, 16, 12, 1), 16: (3, 4, 10, 8, 1)}[n]
    back = "" if n == 16 else rect(x, y, w, h, 2, "#e2f0b4", f'transform="rotate(12 {n/2} {n/2})"')
    return back + rect(x, y, w, h, 1 if n == 16 else 2, W) + scene(x + b, y + b, w - 2 * b, h - 2 * b, "p"), clip("p", x + b, y + b, w - 2 * b, h - 2 * b, 0)
# Launchpad: nine tiles that share one paua sweep, on ink.
def launchpad(n):
    x0, s, g, r = {64: (14.5, 9.4, 3.4, 2.8), 32: (7, 4, 3, 1), 24: (5, 4, 1, 1), 16: (4, 2, 1, 0)}[n]; e = x0 + 3 * s + 2 * g
    return "".join(rect(x0 + c * (s + g), x0 + q * (s + g), s, s, r, "url(#pa)") for q in range(3) for c in range(3)), lg("pa", ["#35d6ad", "#38a6f5", "#a78bff"], x0, x0, e, e)
# Videos: a clapperboard.
def videos(n):
    ink, bar = "#4a1147", "#f3c6ec"
    if n == 64:
        st = "".join(f'<path d="M{13.5+i*10.4:g} 17.2h5.4l-3.6 7.6h-5.4z" fill="{ink}"/>' for i in range(5))
        play = '<path d="M28.4 34.2V43.4Q28.4 45 29.8 44.2L37.4 39.7Q38.7 38.8 37.4 38L29.8 33.4Q28.4 32.6 28.4 34.2Z" fill="#a42f9d"/>'
        return (rect(12.5, 28, 39, 21.6, 4.2, W) + f'<rect x="12.5" y="25" width="39" height="8" fill="{W}"/><g transform="rotate(-11 13 25)"><g clip-path="url(#b)">{rect(12.5, 17.2, 39, 7.6, 0, bar)}{st}</g></g>' + play.replace("34.2V43.4", "35V44.2").replace("45 29.8 44.2", "45.8 29.8 45").replace("L37.4 39.7Q38.7 38.8 37.4 38L29.8 33.4", "L37.4 40.5Q38.7 39.6 37.4 38.8L29.8 34.2").replace("33.4 28.4", "33.4 28.4").replace("32.6 28.4 34.2", "33.4 28.4 35"), clip("b", 12.5, 17.2, 39, 7.6, 2))
    x, y, w, h, b, k = {32: (6, 7, 20, 18, 4, 4), 24: (4, 5, 16, 14, 3, 3), 16: (3, 4, 10, 9, 2, 2)}[n]
    st = "".join(f'<path d="M{x+k*.6+i*k*2:g} {y}h{k}l-{b*.6:g} {b}h-{k}z" fill="{ink}"/>' for i in range(3))
    py, ph, px = y + b + 1 + (h - b - 1) / 2, {32: 4, 24: 2.8, 16: 1.8}[n], n / 2 - {32: 2, 24: 1.4, 16: 1}[n]
    return f'<g clip-path="url(#b)">{rect(x, y, w, b, 0, bar)}{st}</g>' + rect(x, y + b + (1 if n > 16 else 0), w, h - b - (1 if n > 16 else 0), 1 if n == 16 else 2, W) + f'<path d="M{px:g} {py-ph:g}V{py+ph:g}L{px+ph*1.6:g} {py:g}Z" fill="#a42f9d"/>', clip("b", x, y, w, b, 1)
# App Store: a corner shop, its awning in stripes.
def store(n):
    a, wall, door = "#ff8a3d", W, "#1c84cf"
    if n == 64:
        x, y, w, s = 12, 16, 40, 8
        aw = "".join(f'<path d="M{x+i*s} {y+5}H{x+(i+1)*s}V{y+13}a4 4 0 0 1 -8 0Z" fill="{a if i % 2 == 0 else "#ffe9d6"}"/>' for i in range(5))
        return (rect(15, 25, 34, 24.5, 3, wall) + f'<path d="M{x} {y+6}L{x+2.6} {y+1.4}Q{x+3.4} {y} {x+5} {y}H{x+w-5}Q{x+w-3.4} {y} {x+w-2.6} {y+1.4}L{x+w} {y+6}Z" fill="#d9621a"/>' + aw
                + rect(19.6, 36.2, 12.4, 8, 1.6, "#9fd6fb") + f'<path d="M36 49.5V38Q36 36.2 37.8 36.2H42.6Q44.4 36.2 44.4 38V49.5Z" fill="{door}"/>'), ""
    x, y, w, s, ah, wy, wb = {32: (6, 7, 20, 4, 7, 12, 25), 24: (4, 5, 15, 3, 5, 9, 19), 16: (3, 4, 10, 2, 3, 6, 13)}[n]
    if n == 24: x = 4.5
    aw = "".join(rect(x + i * s, y, s, ah, 0, a if i % 2 == 0 else "#ffe9d6") for i in range(5))
    dx, dw = {32: (18, 4), 24: (13, 3), 16: (9, 2)}[n]; wx, ww, wh = {32: (9, 6, 4), 24: (7, 4, 3), 16: (5, 2, 2)}[n]; ty = y + ah + (2 if n == 32 else 1)
    return rect(x + 1, wy, w - 2, wb - wy, 1, wall) + f'<g clip-path="url(#a)">{aw}</g>' + rect(dx, ty, dw, wb - ty, 0, door) + rect(wx, ty, ww, wh, 0, "#9fd6fb"), clip("a", x, y, w, ah, 1)

# ---- Folders: Files' own folder, larger, without a tile. Each glyph: a drawing on 18 units, then 7 and 5 pixels.
S = lambda d, w=2.2: f'<path d="{d}" fill="none" stroke="#fff" stroke-width="{w}" stroke-linecap="round" stroke-linejoin="round"/>'
F = lambda d: f'<path d="{d}" fill="#fff" fill-rule="evenodd"/>'
G = {
 "": None,
 "documents": (F("M4.5 1H10.5L14.5 5V15.5Q14.5 17 13 17H5Q3.5 17 3.5 15.5V2.5Q3.5 1 5 1ZM6.2 7.4V9H11.8V7.4ZM6.2 11.4V13H11.8V11.4Z"), "0111100 0100110 0111110 0100010 0111110 0100010 0111110", "11110 10010 11110 10010 11110"),
 "download": (S("M9 2V11.6M4.8 7.8L9 12L13.2 7.8M3 16.2H15", 2.5), "0001000 0001000 0101010 0011100 0001000 0000000 0111110", "00100 10101 01110 00100 11111"),
 "pictures": (F("M3 2.5H15Q17 2.5 17 4.5V13.5Q17 15.5 15 15.5H3Q1 15.5 1 13.5V4.5Q1 2.5 3 2.5ZM3 13.3H15L10.6 7.2L7.6 11L6 9.2ZM5.4 4.6a1.5 1.5 0 1 0 .01 0Z"), "1111111 1011111 1111011 1110001 1100001 1000000 1111111".replace("1000000", "1000001"), "11111 10111 11101 11000 11111".replace("11000", "11001")),
 "music": (F("M9 1a8 8 0 1 0 .01 0ZM9 5.6a3.4 3.4 0 1 1 -.01 0ZM9 7.6a1.4 1.4 0 1 0 .01 0Z"), "0011100 0111110 1110111 1101011 1110111 0111110 0011100", "01110 11111 11011 11111 01110"),
 "videos": (F("M3 2.5H15Q17 2.5 17 4.5V13.5Q17 15.5 15 15.5H3Q1 15.5 1 13.5V4.5Q1 2.5 3 2.5ZM3 4.4H4Q4.4 4.4 4.4 4.8V6Q4.4 6.4 4 6.4H3Q2.6 6.4 2.6 6V4.8Q2.6 4.4 3 4.4ZM3 8H4Q4.4 8 4.4 8.4V9.6Q4.4 10 4 10H3Q2.6 10 2.6 9.6V8.4Q2.6 8 3 8ZM3 11.6H4Q4.4 11.6 4.4 12V13.2Q4.4 13.6 4 13.6H3Q2.6 13.6 2.6 13.2V12Q2.6 11.6 3 11.6ZM14 4.4H15Q15.4 4.4 15.4 4.8V6Q15.4 6.4 15 6.4H14Q13.6 6.4 13.6 6V4.8Q13.6 4.4 14 4.4ZM14 8H15Q15.4 8 15.4 8.4V9.6Q15.4 10 15 10H14Q13.6 10 13.6 9.6V8.4Q13.6 8 14 8ZM14 11.6H15Q15.4 11.6 15.4 12V13.2Q15.4 13.6 15 13.6H14Q13.6 13.6 13.6 13.2V12Q13.6 11.6 14 11.6ZM6.6 4.4H11.4Q12 4.4 12 5V7.5Q12 8.1 11.4 8.1H6.6Q6 8.1 6 7.5V5Q6 4.4 6.6 4.4ZM6.6 9.9H11.4Q12 9.9 12 10.5V13Q12 13.6 11.4 13.6H6.6Q6 13.6 6 13V10.5Q6 9.9 6.6 9.9Z"), "1111111 0100010 1100011 0111110 1100011 0100010 1111111", "01000 01100 01110 01100 01000"),   # (a strip of film; at 16 pixels, only a triangle)
 "desktop": (F("M3 2H15Q17 2 17 4V11.5Q17 13.5 15 13.5H3Q1 13.5 1 11.5V4Q1 2 3 2ZM4.4 9.4V11.2H13.6V9.4ZM6 15H12V16.6H6Z"), "1111111 1000001 1000001 1011101 1111111 0001000 0011100", "11111 10001 11111 00100 01110"),
 "home": (F("M8 1.7Q9 .8 10 1.7L16.6 7.6Q17.4 8.8 16 9H15V14.8Q15 16.4 13.4 16.4H11V11.2H7V16.4H4.6Q3 16.4 3 14.8V9H2Q.6 8.8 1.4 7.6Z"), "0001000 0011100 0111110 1111111 0110110 0110110 0110110", "00100 01110 11111 01010 01010"),
 "public": (F("M6 2.2a2.9 2.9 0 1 0 .01 0ZM12.6 3.4a2.3 2.3 0 1 0 .01 0ZM.8 15.2V13.4Q.8 9.6 6 9.6T11.2 13.4V15.2ZM12.8 15.2V13.2Q12.8 11 11.4 9.5Q17.2 8.8 17.2 13V15.2Z"), "0110000 0110110 0110110 0000000 1111011 1111011 1111011", "01000 01011 00000 11011 11011"),
 "templates": (S("M3.6 6V3.4Q3.6 2 5 2H7.4M10.6 2H13Q14.4 2 14.4 3.4V6M14.4 12V14.6Q14.4 16 13 16H10.6M7.4 16H5Q3.6 16 3.6 14.6V12", 2.2) + S("M9 6.6V11.4M6.6 9H11.4", 2), "1100011 1000001 0001000 0011100 0001000 1000001 1100011", "11011 10001 00000 10001 11011"),
 "applications": (F("M2.3 1.2H4.3Q5.4 1.2 5.4 2.3V4.3Q5.4 5.4 4.3 5.4H2.3Q1.2 5.4 1.2 4.3V2.3Q1.2 1.2 2.3 1.2ZM8 1.2H10Q11.1 1.2 11.1 2.3V4.3Q11.1 5.4 10 5.4H8Q6.9 5.4 6.9 4.3V2.3Q6.9 1.2 8 1.2ZM13.7 1.2H15.7Q16.8 1.2 16.8 2.3V4.3Q16.8 5.4 15.7 5.4H13.7Q12.6 5.4 12.6 4.3V2.3Q12.6 1.2 13.7 1.2ZM2.3 6.9H4.3Q5.4 6.9 5.4 8V10Q5.4 11.1 4.3 11.1H2.3Q1.2 11.1 1.2 10V8Q1.2 6.9 2.3 6.9ZM8 6.9H10Q11.1 6.9 11.1 8V10Q11.1 11.1 10 11.1H8Q6.9 11.1 6.9 10V8Q6.9 6.9 8 6.9ZM13.7 6.9H15.7Q16.8 6.9 16.8 8V10Q16.8 11.1 15.7 11.1H13.7Q12.6 11.1 12.6 10V8Q12.6 6.9 13.7 6.9ZM2.3 12.6H4.3Q5.4 12.6 5.4 13.7V15.7Q5.4 16.8 4.3 16.8H2.3Q1.2 16.8 1.2 15.7V13.7Q1.2 12.6 2.3 12.6ZM8 12.6H10Q11.1 12.6 11.1 13.7V15.7Q11.1 16.8 10 16.8H8Q6.9 16.8 6.9 15.7V13.7Q6.9 12.6 8 12.6ZM13.7 12.6H15.7Q16.8 12.6 16.8 13.7V15.7Q16.8 16.8 15.7 16.8H13.7Q12.6 16.8 12.6 15.7V13.7Q12.6 12.6 13.7 12.6Z"), "11011011 11011011 00000000 11011011 11011011 00000000 11011011 11011011", "10101 00000 10101 00000 10101"),
 "recent": (S("M9 2a7 7 0 1 0 .01 0ZM9 5.4V9.2L11.6 11", 2.2), "0011100 0101010 1001001 1001101 1000001 0100010 0011100", "01110 10101 10111 10001 01110"),
 "search": (S("M7.6 2.4a5.2 5.2 0 1 0 .01 0ZM11.6 11.6L15.8 15.8", 2.5), "0111000 1000100 1000100 1000100 0111000 0000110 0000011", "01100 10010 10010 01100 00011"),
 "remote": (S("M9 2a7 7 0 1 0 .01 0ZM2.2 9H15.8M9 2Q5.4 5.4 5.4 9T9 16M9 2Q12.6 5.4 12.6 9T9 16", 1.7), "0011100 0101010 1001001 1111111 1001001 0101010 0011100", "01110 10101 11111 10101 01110"),
 "development": (S("M6.4 2.2Q4 2.2 4 4.4V6.8Q4 9 2 9Q4 9 4 11.2V13.6Q4 15.8 6.4 15.8M11.6 2.2Q14 2.2 14 4.4V6.8Q14 9 16 9Q14 9 14 11.2V13.6Q14 15.8 11.6 15.8", 2.2), "0110110 0100010 0100010 1000001 0100010 0100010 0110110", "01010 10001 10001 10001 01010"),
 "games": (F("M5.6 4H12.4Q16.6 4 17.2 11.4Q17.4 15 15 14.6Q13.6 14.4 12 11.8H6Q4.4 14.4 3 14.6Q.6 15 .8 11.4Q1.4 4 5.6 4ZM5 6V7.2H3.8V8.6H5V9.8H6.4V8.6H7.6V7.2H6.4V6ZM12.2 6.7a1.2 1.2 0 1 0 .01 0Z"), "0000000 0111110 1101111 1000101 1101111 1111111 1100011", "00000 01110 11101 11111 10001"),
 "mail": (F("M3 3H15Q17 3 17 5V13Q17 15 15 15H3Q1 15 1 13V5Q1 3 3 3ZM3.2 5.6L9 10.6L14.8 5.6L13.6 4.6L9 8.4L4.4 4.6Z"), "0000000 1111111 0111110 1011101 1100011 1111111 0000000", "11111 01110 10101 11011 11111"),
 "locked": (F("M4.8 7.6V5.6Q4.8 1.2 9 1.2T13.2 5.6V7.6Q14.8 7.8 14.8 9.4V14.8Q14.8 16.6 13 16.6H5Q3.2 16.6 3.2 14.8V9.4Q3.2 7.8 4.8 7.6ZM7 7.6H11V5.6Q11 3.3 9 3.3T7 5.6Z"), "0011100 0100010 0100010 1111111 1111111 1111111 1111111", "01110 01010 11111 11111 11111"),
 "bookmark": (F("M5.4 1.4H12.6Q14.2 1.4 14.2 3V16.6L9 12.8L3.8 16.6V3Q3.8 1.4 5.4 1.4Z"), "0111110 0111110 0111110 0111110 0111110 0110110 0100010", "01110 01110 01110 01110 01010"),
}
FD = lambda a, b: lg("f", [T["front0"], T["front1"]], 0, a, 0, b)
def folder_big(glyph, open_=False):
    glyph = glyph and glyph.replace("#fff", T["glyph"])
    b = '<rect x="6" y="50" width="52" height="4" rx="2" fill="#0b1220" opacity=".26" filter="url(#ts)"/>'
    b += f'<path fill="{T["back"]}" d="M10 15.4H31C34 15.4 34.4 10.6 38 10.6H54.4Q59.4 10.6 59.4 15.6V30H4.6V20.4Q4.6 15.4 10 15.4Z"/>'
    if open_: b += rect(9, 18.5, 46, 20, 2, "#f2fbfa") + '<path d="M7.6 28H56.4Q61.2 28 60.4 32.4L57.6 48.8Q56.8 53 52.4 53H11.6Q7.2 53 6.4 48.8L3.6 32.4Q2.8 28 7.6 28Z" fill="url(#f)"/>'
    else: b += rect(4.6, 22, 54.8, 31, 5, "url(#f)")
    if glyph: b += f'<g transform="translate(32 37.6) scale(1.12) translate(-9 -9)">{glyph}</g>'
    return b
def folder(name, key, open_=False):
    g = G[key]; save(name, 64, FD(22, 53) + BLUR, folder_big(g and g[0], open_))
    for n, (x, y, w, h, t) in {32: (2, 5, 28, 22, 6), 24: (1, 4, 22, 17, 4), 16: (1, 2, 14, 12, 3)}.items():
        up = {32: 2, 24: 2, 16: 1}[n]; r = {32: 3, 24: 2, 16: 1}[n]
        b = rect(x, y + up, w, h - up, r, T["back"]) + rect(x + w / 2, y, w / 2, h / 2, r, T["back"]) + (rect(x + 2, y + up + 1, w - 4, 6, 0, "#f2fbfa") if open_ else "")
        f0 = y + t + (2 if open_ and n > 16 else 0); b += rect(x, f0, w, y + h - f0, r, "url(#f)")
        if key == "applications" and n == 32: b += "".join(rect(11 + i * 4, 13 + j * 4, 3, 3, .6, T["glyph"]) for j in range(3) for i in range(3))   # (nine, on whole pixels)
        elif g and n == 32: b += f'<g transform="translate(16 19) scale(.68) translate(-9 -9)">{g[0].replace("#fff", T["glyph"])}</g>'
        elif g: rows = g[1 if n == 24 else 2].split(); b += _p(rows, 8, 11, 1, T["glyph"]) if len(rows[0]) == 8 else pixels(rows, *((8.5, 11) if n == 24 else (5.5, 7)), 1, T["glyph"]).replace("8.5 ", "8.5 ")
        save(name, n, FD(f0, y + h), b)
# 7 and 5 pixel glyphs sit in a folder 22 and 14 wide: nudge them to whole pixels (one more to the left)
_p = pixels
def pixels(rows, x, y, s, f): return _p(rows, math.floor(x), y, s, f)

# ---- The Trash: a lidded bin; full, its lid lifts on crumpled paper.
def trash(name, full):
    d = lg("f", [T["front0"], T["front1"]], 0, 20, 0, 58) + BLUR
    lid = rect(12, 13.4, 40, 5.4, 2.7, T["back"]) + f'<path d="M26 13.6V11.6Q26 8.4 29.2 8.4H34.8Q38 8.4 38 11.6V13.6" fill="none" stroke="{T["back"]}" stroke-width="3.2"/>'
    ribs = "".join(f'<path d="M{a} 29L{b} 49" stroke="{T["glyph"]}" stroke-opacity=".85" stroke-width="2.8" stroke-linecap="round"/>' for a, b in ((24.4, 25.2), (32, 32), (39.6, 38.8)))
    body = '<path d="M15 21.4H49L46.4 53.2Q46 57.4 41.8 57.4H22.2Q18 57.4 17.6 53.2Z" fill="url(#f)"/>'
    paper = '<path d="M18.6 23L20.4 15.8L26.6 13.4L30.4 17L35.6 11.6L42.6 14.6L45.6 23Z" fill="#e6ebf0"/><path d="M26.6 13.4L30.4 17L28.4 23M35.6 11.6L37.4 18L42.6 14.6" fill="none" stroke="#a3afbb" stroke-width="1.5" stroke-linejoin="round"/>'
    sh = '<rect x="18" y="54.6" width="28" height="4" rx="2" fill="#0b1220" opacity=".26" filter="url(#ts)"/>'
    if full: up = f'<g transform="translate(5.1 9.4) scale(.84)">{paper}{body}{ribs}<g transform="translate(-1 -3.2) rotate(-15 14 18)">{lid}</g></g>'
    save(name, 64, d, sh + (up if full else body + ribs + lid))
    for n, (x, y, w, h, l, xs, rw) in {32: (6, 10, 20, 19, 3, (10, 15, 20), 2), 24: (5, 7, 14, 15, 2, (8, 11, 14), 2), 16: (3, 5, 10, 10, 2, (5, 10), 1)}.items():
        y0 = y - l; hw = {32: 8, 24: 4, 16: 4}[n]; k = {32: 2, 24: 2, 16: 1}[n]; m = {32: 3, 24: 3, 16: 2}[n]
        b = rect(x, y, w, h, {32: 3, 24: 2, 16: 1}[n], "url(#f)") + rect(x, y, w, h / 2, 0, "url(#f)")
        if n == 16: b += rect(5, 7, 1, 6, 0, T["glyph"]) + rect(7, 7, 2, 6, 0, T["glyph"]) + rect(10, 7, 1, 6, 0, T["glyph"])
        else: b += "".join(rect(q + (0 if n == 32 else 0), y + m, rw if n == 32 else 2 if q == 11 else 1, h - 2 * m, 0, T["glyph"]) for q in ((9, 15, 21) if n == 32 else (8, 11, 15)))
        if full: b = f'<path d="M{x+1} {y}L{x+2} {y-l*1.6:g}L{x+w*.32:g} {y-l*2.2:g}L{x+w*.5:g} {y-l*1.4:g}L{x+w*.7:g} {y-l*2.4:g}L{x+w-2} {y-l*1.5:g}L{x+w-1} {y}Z" fill="#dce3ea"/>' + b + rect(x - 1, y, w + 2, {32: 2, 24: 1, 16: 1}[n], 0, T["back"])
        else: b += rect(x - k, y0, w + 2 * k, l, 1, T["back"]) + rect(n / 2 - hw / 2, y0 - k, hw, k, 0, T["back"])
        save(name, n, lg("f", [T["front0"], T["front1"]], 0, y, 0, y + h), b)


# ---- What follows the accent (Settings > General): Files' tile, the folders and the Trash.
#       Files' tile, and its folder's back    folders and Trash: back, front top and bottom   the mark on them
ACCENTS = {
 "blue":     ("#2f93ff", "#0a5cd6", "#b5d8ff",  "#0b52b8", "#4ba6ff", "#1672e8", "#ffffff"),
 "purple":   ("#b45cc6", "#7a2c91", "#e6c4ee",  "#6f2886", "#c573d7", "#8b37a1", "#ffffff"),
 "pink":     ("#ff7db8", "#de3682", "#ffd3e6",  "#b0236a", "#ff86bd", "#e8438d", "#ffffff"),
 "red":      ("#f05a55", "#bd2329", "#f9c5c3",  "#931a20", "#f3635f", "#c92c32", "#ffffff"),
 "orange":   ("#ff9640", "#e26208", "#ffdab8",  "#b04a00", "#ff9d47", "#e86c0e", "#ffffff"),
 "yellow":   ("#f8c62c", "#d99800", "#fff0bd",  "#bd8000", "#ffdb52", "#f3b30c", "#7a4c00"),
 "green":    ("#74c957", "#3a9226", "#d3efc8",  "#2a7519", "#79cd5c", "#449f2f", "#ffffff"),
 "graphite": ("#7f8b9b", "#4d5766", "#d3d9e1",  "#515d6d", "#9aa5b4", "#697586", "#ffffff"),
}
def files_tile(n):
    P = mc.Pal("colour", "files"); P.m2 = T["pale"]
    o, d = (mc.files(P) if n == 64 else mc.small("files", P, n)); return o, d
def accent(name):
    global T, OUT
    T = dict(zip(("tile0", "tile1", "pale", "back", "front0", "front1", "glyph"), ACCENTS[name])); OUT = f"{H}/accent/{name}"; os.makedirs(OUT, exist_ok=True)
    tiled("files", [T["tile0"], T["tile1"]], files_tile)
    for k in G: folder("folder" + ("-" + k if k else ""), k)
    folder("folder-open", "", True)
    trash("trash", False); trash("trash-full", True)
tiled("photos", ["#b4d642", "#7fae1e"], photos)
tiled("launchpad", ["#39405e", "#1f2338"], launchpad)
tiled("videos", ["#cf4fc4", "#93268f"], videos)
tiled("store", ["#45b4f5", "#1a7fd6"], store)
for a in ACCENTS: accent(a)
