#!/usr/bin/env python3
"""Make the launch page's pictures, in the forge VM (ImageMagick and rsvg-convert):

    bin/forge run python3 site/tasman/tools/images.py [NAME...]     (none: all of them, and nothing left from before)

- Screenshots: out/site27/shots/raw/NAME-light.png (and NAME-dark.png, if there is one), taken
  at 2x by shots.sh. Each becomes img/NAME-light-2x.jpg (as taken, progressive) and
  img/NAME-light-1x.jpg (half size, baseline: a G4 decodes baseline JPEG fastest, with
  AltiVec, and it's the one G4 browsers choose).
- The close-ups (crops.json), and what each opens when it's clicked: the whole of the capture it was cut from, at 2x
  (img/large-NAME-light.webp, unless the page shows that capture whole anyway).
- The Tasman wallpapers, from branding/art/wallpapers/g4/large.
- The app icons: G4 Linux's own set, from branding/art/apps (SVG), at 96 and 192 pixels.

img/manifest.json lists each picture's files and its size at 1x, for build.py.
"""
import json
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
SITE = os.path.dirname(HERE)
REPO = os.path.dirname(os.path.dirname(SITE))
RAW = os.environ.get("G4SITE_OUT", os.path.join(REPO, "out", "site27", "shots", "raw"))
IMG = os.path.join(SITE, "img")
# (the wallpapers and icons from a private copy of the tree with patches not in it yet: G4SITE_SRC)
SRC = os.environ.get("G4SITE_SRC", REPO)
WALLS = os.path.join(SRC, "branding", "art", "wallpapers", "g4", "large")

JPEG_2X = ["-strip", "-quality", "78", "-sampling-factor", "4:2:0", "-interlace", "Plane"]
JPEG_1X = ["-strip", "-quality", "84", "-sampling-factor", "4:2:0", "-interlace", "None"]
WEBP_2X = ["-strip", "-quality", "80", "-define", "webp:method=4"]

# The icons: G4 Linux's own set (branding/art/apps), by the names the page uses.
ICONS = {n: "branding/art/apps/%s.svg" % n for n in (
    "activity", "archives", "backups", "books", "browser", "calculator", "calendar", "camera", "console", "contacts",
    "dictionary", "diskutil", "editor", "files", "fontbook", "guide", "help", "lathe", "mail", "maps", "music", "notes", "passwords",
    "photos", "pictures", "podcasts", "reminders", "scan", "settings", "stickies", "store", "terminal", "update", "videos",
    "voicememos")}
# (Benchmark's drawing isn't in that folder: this is the icons package's own, as its apps.py makes it)
ICONS["benchmark"] = os.path.join(SITE, "art", "app-benchmark.svg")

WALLPAPERS = ["aoraki-dusk", "tokangawha", "anchorage", "tonga-island", "totaranui", "wharariki",
              "tasman-lake", "kaiteriteri", "tasman-sea"]


def run(cmd):
    subprocess.run(cmd, check=True)


def size(path):
    out = subprocess.run(["identify", "-format", "%w %h", path], check=True, capture_output=True, text=True).stdout
    w, h = out.split()
    return int(w), int(h)


# Apps whose Dark isn't right yet (their lists or pages stay light): shown in Light only,
# until their builders fix it (reported 18 December).
LIGHT_ONLY = set()


# Activity Monitor shows the computer itself: in the VM it would show the VM. Its picture is drawn here from figures
# recorded on a PowerBook (out/site27/kit-powerbook); until there are some, there's none (a .powerbook file says so).
FROM_POWERBOOK = {"app-activity"}


# Held back until something they show is right (none now).
HOLD = set()


# Pictures whose 1x file is made at the width they're shown at, rather than half the 2x
# (the hero: 844 px in its frame on a 1024-wide screen; build.py HERO_SIZES).
SIZE_1X = {"desktop-hero": 848}


# A window's top corners are round (g4-wm's, 10 pixels at 1x): its capture has whatever was behind
# them, the wallpaper, which the page would show as a speck at each top corner (an orange one by
# Calculator, in front of the sunlit peak). Cut to the colour the picture sits on: the bands'
# white for a window, the cards' grey for a crop of one. (Not the desktop's pictures, nor
# Calculator's on its wallpaper: those are the screen.)
CORNER_2X = 20
BAND, CARD = "#ffffff", "#f5f5f7"


def cut_corners(src, out, colour):
    w, h = size(src)
    r = CORNER_2X
    # (the bottom corners are square: the rounded rectangle runs on past the picture's foot)
    run(["convert", src, "+repage", "(", "-size", "%dx%d" % (w, h), "xc:black", "-fill", "white",
         "-draw", "roundrectangle 0,0 %d,%d %d,%d" % (w - 1, h - 1 + 2 * r, r, r), ")",
         "-alpha", "off", "-compose", "CopyOpacity", "-composite", "-compose", "Over", "-background", colour, "-flatten", out])


def shot(name, manifest):
    if name in HOLD:
        manifest.pop(name, None)
        return
    if name in FROM_POWERBOOK and not os.path.exists(os.path.join(RAW, name + ".powerbook")):
        manifest.pop(name, None)
        return
    entry = {}
    for mode in (("light",) if name in LIGHT_ONLY else ("light", "dark")):
        src = os.path.join(RAW, "%s-%s.png" % (name, mode))
        if not os.path.exists(src):
            continue
        w, h = size(src)
        cut = None
        if name.startswith("app-"):          # (a window)
            cut = os.path.join(IMG, "%s-%s.cut.png" % (name, mode))
            cut_corners(src, cut, BAND)
            src = cut
        two, one = "%s-%s-2x.jpg" % (name, mode), "%s-%s-1x.jpg" % (name, mode)
        # (+repage: a capture put together from parts keeps its first part's canvas otherwise)
        run(["convert", src, "+repage", "-background", "#000", "-flatten"] + JPEG_2X + [os.path.join(IMG, two)])
        run(["convert", src, "+repage", "-background", "#000", "-flatten", "-filter", "Lanczos",
             "-resize", "%dx" % SIZE_1X[name] if name in SIZE_1X else "50%"] + JPEG_1X
            + [os.path.join(IMG, one)])
        if cut:
            os.remove(cut)
        entry[mode] = {"1x": one, "2x": two}
        entry["w"], entry["h"] = (SIZE_1X[name], round(h * SIZE_1X[name] / w)) if name in SIZE_1X else (w // 2, h // 2)
    if "light" not in entry and "dark" in entry:
        entry["light"] = entry.pop("dark")
    if entry:
        manifest[name] = entry
        print("images: %s %dx%d%s" % (name, entry["w"], entry["h"], " (+dark)" if "dark" in entry else ""))


# Each feature's own picture: a tight crop of a 2x capture (crops.json: the capture it comes
# from, in RAW, and the box, x y w in its pixels, 16:10), 720x450 at 2x and 360x225 at 1x.
# A JPEG, or a PNG of 128 colours where that's smaller (flat parts of the interface).
# Dark too where the capture has a Dark twin of the same size.
CROPS = os.path.join(HERE, "crops.json")
DETAIL = os.environ.get("G4SITE_DETAIL", os.path.join(REPO, "out", "site27", "shots", "detail"))
CROP_2X, CROP_1X = (720, 450), (360, 225)


def crop(name, spec, manifest):
    if not spec.get("box"):              # (not shot yet: the page shows a placeholder)
        manifest.pop(name, None)
        return
    x, y, w = spec["box"]
    h = round(w * 10 / 16)
    entry = {}
    for mode in (("light",) if spec.get("light_only") else ("light", "dark")):
        src = os.path.join(RAW, "%s-%s.png" % (spec["from"], mode))
        if not os.path.exists(src):
            src = os.path.join(DETAIL, "%s-%s.png" % (spec["from"], mode))   # (taken for a crop only)
        if not os.path.exists(src):
            continue
        sw, sh = size(src)
        if x + w > sw or y + h > sh:
            print("images: %s: the box %d,%d %dx%d is outside %s (%dx%d)" % (name, x, y, w, h, os.path.basename(src), sw, sh))
            continue
        base = os.path.join(IMG, "%s-%s" % (name, mode))
        tmp = base + ".tmp.png"
        cut = None
        if spec["from"].startswith("app-") and (x < CORNER_2X or x + w > sw - CORNER_2X) and y < CORNER_2X:
            cut = base + ".cut.png"          # (a window's top corner in the box)
            cut_corners(src, cut, CARD)
            src = cut
        run(["convert", src, "-crop", "%dx%d+%d+%d" % (w, h, x, y), "+repage", "-background", "#fff", "-flatten",
             "-filter", "Lanczos", "-resize", "%dx%d!" % CROP_2X, tmp])
        files, best = {}, None
        for ext in ("jpg", "png"):
            got = {}
            for scale, (cw, ch) in (("2x", CROP_2X), ("1x", CROP_1X)):
                out = "%s-%s-%s.%s" % (name, mode, scale, ext)
                resize = [] if scale == "2x" else ["-filter", "Lanczos", "-resize", "%dx%d!" % (cw, ch)]
                if ext == "jpg":
                    run(["convert", tmp] + resize + (JPEG_2X if scale == "2x" else JPEG_1X) + [os.path.join(IMG, out)])
                else:
                    run(["convert", tmp] + resize + ["-strip", "-dither", "None", "-colors", "128", "PNG8:" + os.path.join(IMG, out)])
                got[scale] = out
            weight = sum(os.path.getsize(os.path.join(IMG, f)) for f in got.values())
            if best is None or weight < best[0]:
                if best:
                    for f in best[1].values():
                        os.remove(os.path.join(IMG, f))
                best = (weight, got)
            else:
                for f in got.values():
                    os.remove(os.path.join(IMG, f))
        os.remove(tmp)
        if cut:
            os.remove(cut)
        entry[mode] = best[1]
    if not entry:
        manifest.pop(name, None)
        return
    entry["w"], entry["h"] = CROP_1X
    manifest[name] = entry
    print("images: %s from %s%s, %s" % (name, spec["from"], " (+dark)" if "dark" in entry else "",
                                        entry["light"]["2x"].rsplit(".", 1)[1]))


# A close-up opens larger when it's clicked: the whole of the capture it was cut from, at 2x. Where the page shows that
# capture whole anyway it's that picture's own file. The others are WebP: only a browser that can open them asks for
# them (build.py enlarge()), and all of those read it. large.json (the one beside the captures, if there is one, or else
# the one here) gives the part to show of a capture ([x, y, w, h] in its pixels), or null for one that isn't to open.
def large(name, manifest):
    entry, key = {}, "large-" + name
    for mode in ("light", "dark"):
        src = next((f for f in (os.path.join(d, "%s-%s.png" % (name, mode)) for d in (RAW, DETAIL)) if os.path.exists(f)), None)
        if not src:
            continue
        parts = [p for p in (os.path.join(os.path.dirname(src), "large.json"), os.path.join(HERE, "large.json")) if os.path.exists(p)]
        box = json.load(open(parts[0])).get(name, "") if parts else ""
        if box is None:
            continue
        w, h = box[2:] if box else size(src)
        out = "%s-%s.webp" % (key, mode)
        run(["convert", src, "+repage"] + (["-crop", "%dx%d+%d+%d" % (w, h, box[0], box[1]), "+repage"] if box else [])
            + ["-background", "#fff", "-flatten"] + WEBP_2X + [os.path.join(IMG, out)])
        entry[mode] = {"2x": out}
        entry["w"], entry["h"] = w // 2, h // 2
        if box:
            entry["part"] = [box[0], w]
    if "light" not in entry:
        manifest.pop(key, None)
        return
    manifest[key] = entry
    print("images: %s %dx%d%s" % (key, entry["w"], entry["h"], " (+dark)" if "dark" in entry else ""))


def wallpaper(name, manifest):
    src = os.path.join(WALLS, name + ".jpg")
    lead = name == "aoraki-dusk"
    w1 = 980 if lead else 320
    h1 = w1 * 3 // 4
    one, two = "wall-%s-1x.jpg" % name, "wall-%s-2x.jpg" % name
    run(["convert", src, "-filter", "Lanczos", "-resize", "%dx%d" % (w1, h1)] + JPEG_1X + [os.path.join(IMG, one)])
    w2 = min(w1 * 2, 1680)
    run(["convert", src, "-filter", "Lanczos", "-resize", "%dx%d" % (w2, w2 * 3 // 4)] + JPEG_2X + [os.path.join(IMG, two)])
    manifest["wall-" + name] = {"w": w1, "h": h1, "light": {"1x": one, "2x": two}}


def icon(name, rel, manifest):
    src = os.path.join(SRC, rel)
    if not os.path.exists(src):
        print("images: no icon for %s (%s)" % (name, rel), file=sys.stderr)
        return
    files = {}
    for px, tag in ((96, "1x"), (192, "2x")):
        out = os.path.join(IMG, "icon-%s-%s.png" % (name, tag))
        if src.endswith(".svg"):
            run(["rsvg-convert", "-w", str(px), "-h", str(px), src, "-o", out])
        else:
            run(["convert", src, "-filter", "Lanczos", "-resize", "%dx%d" % (px, px), out])
        run(["convert", out, "-strip", "-define", "png:compression-level=9", out])
        files[tag] = os.path.basename(out)
    manifest["icon-" + name] = {"w": 96, "h": 96, "light": files}


def whole():
    """The captures the page shows whole, as its words name them (content.json)."""
    found = set()

    def look(o):
        for k, v in (o.items() if isinstance(o, dict) else enumerate(o) if isinstance(o, list) else ()):
            if k == "shot" and isinstance(v, str) and not v.startswith("x-"):
                found.add(v)
            look(v)
    look(json.load(open(os.path.join(SITE, "content.json"), encoding="utf-8")))
    return found


def share(manifest):
    """What a shared link shows (1200x630): tools/share.svg, with the hero's picture in its screen."""
    src = os.path.join(HERE, "share.svg")
    hero = os.path.join(RAW, "desktop-hero-light.png")
    if not (os.path.exists(src) and os.path.exists(hero)):
        return
    root = os.environ.get("G4SITE_ROOT", os.path.expanduser("~/work/site27/root"))      # (Inter, the desktop's own type)
    if not os.path.isdir(root + "/usr/share/fonts/inter"):
        raise RuntimeError("images: share: no usr/share/fonts/inter in %s, so its words would be empty boxes (G4SITE_ROOT)" % root)
    tmp = os.path.join(IMG, ".share")
    os.makedirs(tmp, exist_ok=True)
    run(["convert", hero, "-resize", "1120x", os.path.join(tmp, "screen.png")])
    run(["convert", os.path.join(WALLS, "aoraki-dusk.jpg"), "-resize", "1200x", "-gravity", "center", "-crop", "1200x630+0+60", "+repage",
         "-blur", "0x14", "-modulate", "70", os.path.join(tmp, "back.jpg")])
    shutil.copy(src, tmp)
    fonts = os.path.join(tmp, "fonts.conf")
    open(fonts, "w").write('<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">\n<fontconfig><dir>%s/usr/share/fonts/inter</dir>'
                           '<cachedir>%s</cachedir></fontconfig>\n' % (root, os.path.join(tmp, "cache")))
    subprocess.run(["rsvg-convert", os.path.join(tmp, "share.svg"), "-o", os.path.join(tmp, "share.png")], check=True,
                   env=dict(os.environ, FONTCONFIG_FILE=fonts))
    run(["convert", os.path.join(tmp, "share.png")] + JPEG_1X + [os.path.join(IMG, "share.jpg")])
    shutil.rmtree(tmp)
    w, h = size(os.path.join(IMG, "share.jpg"))
    manifest["share"] = {"w": w, "h": h, "light": {"1x": "share.jpg"}}
    print("images: share %dx%d" % (w, h))


def main():
    os.makedirs(IMG, exist_ok=True)
    path = os.path.join(IMG, "manifest.json")
    only = set(sys.argv[1:])
    manifest = json.load(open(path)) if only and os.path.exists(path) else {}
    taken = {f.rsplit("-", 1)[0] for f in os.listdir(RAW) if f.endswith(("-light.png", "-dark.png"))} if os.path.isdir(RAW) else set()
    names = sorted(taken & whole())
    todo = [(shot, n) for n in names if not only or n in only]
    if not only or "walls" in only:
        todo += [(wallpaper, w) for w in WALLPAPERS]
    crops = {k: v for k, v in json.load(open(CROPS)).items() if not k.startswith("_")} if os.path.exists(CROPS) else {}
    todo += [(crop, n, spec) for n, spec in crops.items() if not only or "crops" in only or n in only or spec["from"] in only]
    seen = whole()
    for f in sorted({spec["from"] for spec in crops.values() if spec.get("box")} - seen):
        if not only or only & ({"crops", "large", f} | {n for n, spec in crops.items() if spec["from"] == f}):
            todo += [(large, f)]
    todo += [(icon, n, rel) for n, rel in ICONS.items() if not only or "icons" in only or "icon-" + n in only]
    if not only or "share" in only:
        todo += [(share,)]
    # (several at once: each is a few runs of ImageMagick on files of its own; G4SITE_JOBS says how many)
    with ThreadPoolExecutor(int(os.environ.get("G4SITE_JOBS", "3"))) as pool:
        list(pool.map(lambda t: t[0](*t[1:], manifest), todo))
    for n, spec in crops.items():            # (which picture each close-up opens, and how far across that it lies, in tenths)
        if n in manifest and spec.get("box"):
            for k in ("large", "at"):
                manifest[n].pop(k, None)
            opens = spec["from"] if spec["from"] in seen else "large-" + spec["from"]
            if opens in manifest:
                manifest[n]["large"], (x, y, w) = opens, spec["box"]
                left, wide = manifest[opens].get("part", (0, manifest[opens]["w"] * 2))
                manifest[n]["at"] = max(0, min(10, round(10 * (x + w / 2 - left) / wide)))
    with open(path, "w") as f:
        json.dump(manifest, f, indent=1, sort_keys=True)
    if not only:                             # (this tool's own files that nothing names any more)
        named = {f for m in manifest.values() for k in ("light", "dark") for f in m.get(k, {}).values()} | {"manifest.json", "disc.json"}
        for f in sorted(set(os.listdir(IMG)) - named):
            os.remove(os.path.join(IMG, f))
    total = sum(os.path.getsize(os.path.join(IMG, x)) for x in os.listdir(IMG))
    print("images: %d pictures, img/ %d KB" % (len(manifest), total // 1024))


if __name__ == "__main__":
    main()
