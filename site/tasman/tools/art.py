#!/usr/bin/env python3
"""Draw the launch page's illustrations into site/tasman/art/: each G4 Mac, the CD,
and the G4 mark (copied from the live site's). Our own drawings, in soft gradients:
no filters or blur, so a G4 draws them as quickly as any picture.

    python3 site/tasman/tools/art.py

Each machine shows Minerale on its screen: a dusk sky over Aoraki, with the menu bar
and the Dock as two quiet lines."""
import os
import shutil

HERE = os.path.dirname(os.path.abspath(__file__))
SITE = os.path.dirname(HERE)
ART = os.path.join(SITE, "art")

DEFS = """<defs>
<linearGradient id="alu" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#f4f5f7"/><stop offset="1" stop-color="#c3c6cb"/></linearGradient>
<linearGradient id="aluh" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#b9bcc1"/><stop offset=".5" stop-color="#eceef0"/><stop offset="1" stop-color="#b9bcc1"/></linearGradient>
<linearGradient id="ti" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#dcdfe3"/><stop offset="1" stop-color="#a7acb3"/></linearGradient>
<linearGradient id="wh" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ffffff"/><stop offset="1" stop-color="#e2e4e8"/></linearGradient>
<linearGradient id="whs" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#e6e8ec"/><stop offset=".5" stop-color="#ffffff"/><stop offset="1" stop-color="#d9dce1"/></linearGradient>
<linearGradient id="chrome" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#8e939b"/><stop offset=".45" stop-color="#f7f8f9"/><stop offset="1" stop-color="#9ba0a8"/></linearGradient>
<linearGradient id="clear" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#e8f2fb" stop-opacity=".75"/><stop offset="1" stop-color="#c9dbec" stop-opacity=".45"/></linearGradient>
<linearGradient id="sky" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#9fb4bf"/><stop offset=".55" stop-color="#5d7180"/><stop offset="1" stop-color="#1d262d"/></linearGradient>
<linearGradient id="peak" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ffe3c4"/><stop offset=".6" stop-color="#e8875a"/><stop offset="1" stop-color="#5b4a4a"/></linearGradient>
<linearGradient id="glare" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".16"/><stop offset=".45" stop-color="#fff" stop-opacity="0"/></linearGradient>
<radialGradient id="floor" cx=".5" cy=".5" r=".5"><stop offset="0" stop-color="#000" stop-opacity=".22"/><stop offset="1" stop-color="#000" stop-opacity="0"/></radialGradient>
</defs>"""


def svg(body, w=320, h=200):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" width="%d" height="%d">%s%s</svg>\n'
            % (w, h, w, h, DEFS, body))


def screen(x, y, w, h, r=1.5):
    """Minerale at dusk: the sky, Aoraki lit orange, dark ridges, the menu bar and the Dock."""
    def px(fx):
        return x + fx * w

    def py(fy):
        return y + fy * h
    peak = "M%.1f %.1f L%.1f %.1f L%.1f %.1f L%.1f %.1f L%.1f %.1f Z" % (
        px(.22), py(.78), px(.52), py(.2), px(.62), py(.28), px(.86), py(.62), px(.6), py(.82))
    ridge_l = "M%.1f %.1f L%.1f %.1f L%.1f %.1f L%.1f %.1f Z" % (x, py(.46), px(.42), py(1), x, py(1), x, py(.46))
    ridge_r = "M%.1f %.1f L%.1f %.1f L%.1f %.1f Z" % (x + w, py(.34), x + w, py(1), px(.5), py(1))
    dock_w = w * .5
    return ('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f" fill="url(#sky)"/>' % (x, y, w, h, r)
            + '<path d="%s" fill="url(#peak)"/>' % peak
            + '<path d="%s" fill="#2b3430"/><path d="%s" fill="#222b29"/>' % (ridge_l, ridge_r)
            + '<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" fill="#f4f4f6" opacity=".85"/>' % (x, y, w, max(h * .035, 1.6))
            + '<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f" fill="#e9ecf0" opacity=".55"/>' % (
                x + (w - dock_w) / 2, py(.9), dock_w, h * .065, h * .02)
            + '<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" fill="url(#glare)"/>' % (x, y, w, h))


def floor(cx, cy, rx, ry=7):
    return '<ellipse cx="%s" cy="%s" rx="%s" ry="%s" fill="url(#floor)"/>' % (cx, cy, rx, ry)


def powerbook():
    # The aluminium PowerBook, open, front on: a thin even bezel, the hinge, and the base's
    # front edge with its thumb notch.
    return svg(floor(160, 186, 130, 8)
        + '<rect x="66" y="22" width="188" height="132" rx="7" fill="url(#alu)" stroke="#a3a7ad" stroke-width=".8"/>'
        + '<rect x="74" y="30" width="172" height="113" rx="2" fill="#0d0f13"/>'
        + screen(76, 32, 168, 109)
        + '<path d="M58 154h204l8 14a4 4 0 0 1-3.6 5.4H53.6A4 4 0 0 1 50 168z" fill="url(#aluh)" stroke="#a3a7ad" stroke-width=".8"/>'
        + '<path d="M60 157h200" stroke="#fff" stroke-opacity=".8" stroke-width=".8"/>'
        + '<path d="M146 173.4h28l-2-4h-24z" fill="#b7bbc1"/>')


def titanium():
    # The Titanium: a wide 3:2 screen, a slim bezel, a darker hinge strip, a very thin base.
    return svg(floor(160, 184, 140, 7)
        + '<rect x="50" y="30" width="220" height="134" rx="4" fill="url(#ti)" stroke="#8e939b" stroke-width=".8"/>'
        + '<rect x="56" y="36" width="208" height="122" rx="1.5" fill="#0d0f13"/>'
        + screen(57, 37, 206, 120)
        + '<rect x="52" y="164" width="216" height="4" fill="#4a4e55"/>'
        + '<path d="M40 168h240l6 7a2.6 2.6 0 0 1-2 4.2H36a2.6 2.6 0 0 1-2-4.2z" fill="url(#ti)" stroke="#8e939b" stroke-width=".8"/>')


def ibook():
    # The iBook G4: white, softly rounded, a wider white bezel, a rounder base.
    return svg(floor(160, 186, 128, 8)
        + '<rect x="70" y="20" width="180" height="134" rx="12" fill="url(#wh)" stroke="#c9ccd2" stroke-width=".9"/>'
        + '<rect x="84" y="32" width="152" height="112" rx="3" fill="#0d0f13"/>'
        + screen(86, 34, 148, 108)
        + '<path d="M62 154h196c5 0 9 3 11 7l2 5a6 6 0 0 1-5.6 8H54.6a6 6 0 0 1-5.6-8l2-5c2-4 6-7 11-7z" fill="url(#whs)" stroke="#c9ccd2" stroke-width=".9"/>'
        + '<path d="M146 174h28" stroke="#c9ccd2" stroke-width="1.2" stroke-linecap="round"/>')


def imac():
    # The iMac G4: the screen in its clear rim, floating on a chrome arm over a white dome.
    return svg(floor(160, 190, 74, 7)
        + '<path d="M156 150c-1-12-2-20 0-30 2-8 6-14 8-20" fill="none" stroke="url(#chrome)" stroke-width="7" stroke-linecap="round"/>'
        + '<path d="M156 150c-1-12-2-20 0-30 2-8 6-14 8-20" fill="none" stroke="#fff" stroke-opacity=".55" stroke-width="1.6" stroke-linecap="round" transform="translate(-1.5 0)"/>'
        + '<path d="M100 188a60 46 0 0 1 120 0z" fill="url(#wh)" stroke="#c9ccd2" stroke-width=".9"/>'
        + '<path d="M118 172a44 32 0 0 1 84 0" fill="none" stroke="#fff" stroke-width="2" opacity=".9"/>'
        + '<rect x="86" y="10" width="148" height="104" rx="9" fill="url(#clear)" stroke="#b9c5d1" stroke-width=".9"/>'
        + '<rect x="91" y="15" width="138" height="94" rx="5" fill="url(#wh)" stroke="#d4d7dc" stroke-width=".6"/>'
        + '<rect x="98" y="21" width="124" height="80" rx="1.5" fill="#0d0f13"/>'
        + screen(99, 22, 122, 78)
        + '<circle cx="160" cy="105.5" r="1.4" fill="#c9ccd2"/>')


def emac():
    # The eMac: a tall white all-in-one, the screen above, the drive slot and speakers below.
    return svg(floor(160, 191, 80, 7)
        + '<path d="M96 12h128a10 10 0 0 1 10 10v150a8 8 0 0 1-8 8H94a8 8 0 0 1-8-8V22a10 10 0 0 1 10-10z" fill="url(#wh)" stroke="#c9ccd2" stroke-width=".9"/>'
        + '<rect x="100" y="24" width="120" height="96" rx="6" fill="#d8dbe0"/>'
        + '<rect x="104" y="28" width="112" height="88" rx="4" fill="#0d0f13"/>'
        + screen(106, 30, 108, 84, 3)
        + '<path d="M128 140h64" stroke="#8d929a" stroke-width="2" stroke-linecap="round"/>'
        + ''.join('<circle cx="%d" cy="%d" r=".9" fill="#b7bbc2"/>' % (x, y) for x in range(100, 118, 4) for y in range(150, 168, 4))
        + ''.join('<circle cx="%d" cy="%d" r=".9" fill="#b7bbc2"/>' % (x, y) for x in range(204, 222, 4) for y in range(150, 168, 4))
        + '<circle cx="160" cy="162" r="3" fill="none" stroke="#b7bbc2" stroke-width="1"/>'
        + '<path d="M98 180h124v6a3 3 0 0 1-3 3H101a3 3 0 0 1-3-3z" fill="#d3d6db"/>')


def powermac():
    # The Power Mac G4 tower: the silver case between its four clear handles, the drive
    # door and the round button in front.
    handles = ('<path d="M108 34V14a8 8 0 0 1 8-8h88a8 8 0 0 1 8 8v20" fill="none" stroke="url(#clear)" stroke-width="7"/>'
               '<path d="M108 34V14a8 8 0 0 1 8-8h88a8 8 0 0 1 8 8v20" fill="none" stroke="#a9b8c6" stroke-width="1" opacity=".8"/>'
               '<path d="M108 176v6a6 6 0 0 0 6 6h92a6 6 0 0 0 6-6v-6" fill="none" stroke="url(#clear)" stroke-width="7"/>'
               '<path d="M108 176v6a6 6 0 0 0 6 6h92a6 6 0 0 0 6-6v-6" fill="none" stroke="#a9b8c6" stroke-width="1" opacity=".8"/>')
    return svg(floor(160, 192, 70, 6) + handles
        + '<rect x="104" y="28" width="112" height="152" rx="4" fill="url(#alu)" stroke="#a3a7ad" stroke-width=".9"/>'
        + '<rect x="112" y="40" width="96" height="30" rx="2" fill="url(#aluh)" stroke="#b3b7bd" stroke-width=".7"/>'
        + '<path d="M124 56h72" stroke="#7d828a" stroke-width="1.6" stroke-linecap="round"/>'
        + '<rect x="112" y="76" width="96" height="30" rx="2" fill="url(#aluh)" stroke="#b3b7bd" stroke-width=".7"/>'
        + ''.join('<circle cx="%d" cy="%d" r=".9" fill="#9aa0a8"/>' % (x, y) for x in range(124, 200, 5) for y in range(118, 150, 5))
        + '<circle cx="160" cy="164" r="6" fill="url(#chrome)" stroke="#8e939b" stroke-width=".8"/>'
        + '<circle cx="160" cy="164" r="2" fill="#fff" opacity=".8"/>')


def cube():
    # The Cube: a clear acrylic cube, the silver cube within it floating above the ground,
    # the drive's slot on top. Drawn in isometric.
    def iso(x, y, z):
        return 160 + (x - y) * 0.866, 112 + (x + y) * 0.5 - z

    def face(pts, fill, stroke="#9fb1c2", sw=.9, op=1):
        d = "M" + " L".join("%.1f %.1f" % iso(*p) for p in pts) + "Z"
        return '<path d="%s" fill="%s" stroke="%s" stroke-width="%s" opacity="%s"/>' % (d, fill, stroke, sw, op)
    s, i, lift = 74, 56, 9
    o = (s - i) / 2
    inner = (face([(o, o + i, lift), (o + i, o + i, lift), (o + i, o + i, lift + i), (o, o + i, lift + i)], "url(#aluh)", "#9ba0a8")
             + face([(o + i, o, lift), (o + i, o + i, lift), (o + i, o + i, lift + i), (o + i, o, lift + i)], "url(#alu)", "#9ba0a8")
             + face([(o, o, lift + i), (o + i, o, lift + i), (o + i, o + i, lift + i), (o, o + i, lift + i)], "#f6f7f8", "#9ba0a8"))
    sx, sy = iso(o + i * .25, o + i * .5, lift + i)
    ex, ey = iso(o + i * .75, o + i * .5, lift + i)
    slot = '<path d="M%.1f %.1f L%.1f %.1f" stroke="#5c6168" stroke-width="2" stroke-linecap="round"/>' % (sx, sy, ex, ey)
    outer = (face([(0, s, 0), (s, s, 0), (s, s, s), (0, s, s)], "url(#clear)", "#a9bccd", .9, .85)
             + face([(s, 0, 0), (s, s, 0), (s, s, s), (s, 0, s)], "url(#clear)", "#a9bccd", .9, .7)
             + face([(0, 0, s), (s, 0, s), (s, s, s), (0, s, s)], "#eef5fb", "#a9bccd", .9, .55))
    hx, hy = iso(s, s, s)
    shine = '<path d="M%.1f %.1f L%.1f %.1f" stroke="#fff" stroke-width="1.4" opacity=".9"/>' % (hx, hy, hx, hy + s)
    return svg(floor(160, 188, 80, 9) + inner + slot + outer + shine)


def mini():
    # The Mac mini G4: a low square box, white on top, aluminium round its sides, the
    # drive's slot in front. Isometric.
    def iso(x, y, z):
        return 160 + (x - y) * 0.866, 92 + (x + y) * 0.5 - z
    s, t = 92, 22

    def face(pts, fill, stroke="#a3a7ad"):
        d = "M" + " L".join("%.1f %.1f" % iso(*p) for p in pts) + "Z"
        return '<path d="%s" fill="%s" stroke="%s" stroke-width=".9"/>' % (d, fill, stroke)
    sx, sy = iso(s * .3, s, t * .55)
    ex, ey = iso(s * .7, s, t * .55)
    lx, ly = iso(s * .88, s, t * .3)
    return svg(floor(160, 186, 96, 10)
        + face([(0, s, 0), (s, s, 0), (s, s, t), (0, s, t)], "url(#aluh)")
        + face([(s, 0, 0), (s, s, 0), (s, s, t), (s, 0, t)], "url(#alu)")
        + face([(0, 0, t), (s, 0, t), (s, s, t), (0, s, t)], "url(#wh)", "#c9ccd2")
        + '<path d="M%.1f %.1f L%.1f %.1f" stroke="#55595f" stroke-width="1.8" stroke-linecap="round"/>' % (sx, sy, ex, ey)
        + '<circle cx="%.1f" cy="%.1f" r="1.3" fill="#fff" stroke="#b5b9bf" stroke-width=".5"/>' % (lx, ly))


def cd():
    # A CD, seen from above: silver with the light caught in it, and the label ring.
    rings = "".join('<circle cx="180" cy="180" r="%d" fill="none" stroke="#fff" stroke-opacity="%.2f" stroke-width="1"/>'
                    % (r, .08 + (r % 7) * .015) for r in range(60, 172, 5))
    body = ('<defs><radialGradient id="disc" cx=".5" cy=".5" r=".5"><stop offset=".3" stop-color="#f1f3f6"/><stop offset="1" stop-color="#c6cbd2"/></radialGradient>'
            '<linearGradient id="sheen" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#9fe8ff" stop-opacity=".55"/><stop offset=".3" stop-color="#ffffff" stop-opacity="0"/>'
            '<stop offset=".55" stop-color="#ffd59e" stop-opacity=".5"/><stop offset=".75" stop-color="#c9a6ff" stop-opacity=".45"/><stop offset="1" stop-color="#ffffff" stop-opacity="0"/></linearGradient>'
            '<radialGradient id="cdfloor" cx=".5" cy=".5" r=".5"><stop offset="0" stop-color="#000" stop-opacity=".18"/><stop offset="1" stop-color="#000" stop-opacity="0"/></radialGradient></defs>'
            '<ellipse cx="180" cy="186" rx="176" ry="176" fill="url(#cdfloor)"/>'
            '<circle cx="180" cy="180" r="172" fill="url(#disc)" stroke="#b4bac2" stroke-width="1"/>'
            '<circle cx="180" cy="180" r="172" fill="url(#sheen)"/>' + rings
            + '<circle cx="180" cy="180" r="56" fill="#e6e9ee" stroke="#c2c7ce"/>'
            '<circle cx="180" cy="180" r="40" fill="none" stroke="#cfd3d9" stroke-width="6"/>'
            '<circle cx="180" cy="180" r="18" fill="#fff" stroke="#b4bac2"/>')
    return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 360 360" width="360" height="360">%s</svg>\n' % body


def main():
    os.makedirs(ART, exist_ok=True)
    for name, fn in (("powerbook", powerbook), ("titanium", titanium), ("ibook", ibook), ("imac", imac),
                     ("emac", emac), ("powermac", powermac), ("cube", cube), ("mini", mini), ("cd", cd)):
        with open(os.path.join(ART, name + ".svg"), "w") as f:
            f.write(fn())
    # G4 Linux's mark, as branding/art/make-mark.py makes it: in the bar and the footer, and in the browser's tab.
    for name, mark in (("g4.svg", "mark-paua.svg"), ("favicon.svg", "mark-favicon.svg")):
        shutil.copyfile(os.path.join(SITE, "..", "..", "branding", "art", mark), os.path.join(ART, name))
    print("art: %s" % ", ".join(sorted(os.listdir(ART))))


if __name__ == "__main__":
    main()
