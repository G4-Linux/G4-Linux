#!/usr/bin/env python3
"""Build the G4 Linux 27 Tasman launch site: site/tasman -> site/tasman/public.

    python3 site/tasman/build.py                 the preview: unlisted, on an address of its own
    python3 site/tasman/build.py --live          the same page for https://g4linux.com -> site/tasman/live
    python3 site/tasman/build.py --live --into site/public    ...and put in the live site's own files, just built
    python3 site/tasman/build.py --with maps,sleep    with features that are off in content.json's "optional"
    python3 site/tasman/build.py --pictures      only the names of the pictures these pages ask for (tools/final.py)
    python3 -m http.server -d site/tasman/public 8027

Standard library only; nothing is fetched, and the page has no JavaScript. The words are
in content.json (the technical page's in technical.md: technical.py; those of /steps in steps.md: steps.py; those of /speed in
speed.md, and its figures in timings.csv: speed.py), the stylesheet is style.css (and technical.css for those three pages), the drawings are in art/, and the pictures
are in img/: made by tools/images.py from the screenshots, with img/manifest.json listing
each one's size. In the preview a picture that isn't made yet shows as a labelled
placeholder, so the page always builds.

This is a page set of its own: it never touches site/public or the live site's build.
The preview has its own Vercel project, g4linux-27-preview (linked in site/tasman/.vercel,
never the live site's g4-linux), unlisted: noindex in every page, in an X-Robots-Tag
header (vercel.json) and in robots.txt. Building never puts anything online.

--live leaves all of that out: the pages may be listed, they name their address and have a picture for
sharing (img/share.jpg), and the footer has no preview line. It stops if any picture is still to come, or if they
weren't all taken from the finished disc (img/disc.json, which tools/final.py writes when it has taken them).
--into FOLDER (site/public, straight after site/build.py has made it) then makes this the site's home page: the old
page, its pictures and its script go, and what G4 Linux computers fetch from there stays (store.conf).

The pictures: tools/final.py takes them all from the finished disc, in one go. Its parts: tools/build-apps.sh builds the
apps in the forge VM, tools/sample-home.py
makes a made-up home, tools/shots.sh runs a 2x screen (tools/screens.sh: several), tools/shoot-*.sh
take the shots, tools/images.py sizes them, tools/art.py draws the machines, and tools/preview.mjs
takes the page's own screenshots.
"""
import datetime
import hashlib
import html
import html.parser
import json
import os
import re
import shutil
import sys
import tempfile
from zoneinfo import ZoneInfo

sys.dont_write_bytecode = True            # (speed.py, steps.py and technical.py are read from here, and leave nothing beside them)
import speed                              # noqa: E402
from steps import Steps                   # noqa: E402
from technical import Technical           # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
LIVE = "--live" in sys.argv[1:]
WITH = sys.argv[sys.argv.index("--with") + 1].split(",") if "--with" in sys.argv else []
INTO = sys.argv[sys.argv.index("--into") + 1] if "--into" in sys.argv else None
URL = "https://g4linux.com"
OUT = os.path.join(HERE, "live" if LIVE else "public")
IMG = os.path.join(HERE, "img")


def esc(t):
    return html.escape(str(t), quote=True)


def inline(t):
    """Words from content.json: escaped, with **bold**, *italic*, `what to type` and [text](href)."""
    t = esc(t)
    t = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", t)
    t = re.sub(r"\*(.+?)\*", r"<em>\1</em>", t)
    t = re.sub(r"`([^`]+)`", r"<code>\1</code>", t)
    t = re.sub(r"\[([^\]]+)\]\(([^)\s]+)\)", r'<a href="\2">\1</a>', t)
    return re.sub(r"\^(\d+)", r'<sup><a href="#note-\1">\1</a></sup>', t)


def number(n):
    """27 as twenty-seven (up to 99)."""
    ones = ("zero one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen "
            "seventeen eighteen nineteen").split()
    tens = "twenty thirty forty fifty sixty seventy eighty ninety".split()
    return ones[n] if n < 20 else tens[n // 10 - 2] + ("-" + ones[n % 10] if n % 10 else "")


def plain(t):
    return esc(re.sub(r"\*\*?|\^\d+|\[([^\]]+)\]\([^)]+\)", lambda m: m.group(1) or "", str(t)))


# The hero's picture is shown 844 px wide where the page is 980 px or wider (a G4's 1024-wide
# screen included: the frame's 980, less its padding and the lid's and screen's borders), and
# about 90% of narrower windows. Its 1x file is made at 848 px (images.py SIZE_1X), so a G4
# fetches and draws it at its own size, with nothing scaled.
HERO_SIZES = "(min-width: 980px) 844px, calc(90vw - 40px)"


DOT = '<img class="dot" src="/api/page" width="1" height="1" alt="">\n'      # the end of each page: counts it (site/lib/hits.js)


class Parts(html.parser.HTMLParser):
    """The parts of a page that are laid out only as they come near the window, and how many letters each has, spaces left
    out: the home page's bands, and the sections, pieces and long lists of the pages to read. Named as tools/band-heights.mjs names them."""
    VOID = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"}

    def __init__(self):
        super().__init__()
        self.count, self.open, self.before = {}, [], []     # (before: what has just closed beside this, the last two)

    @classmethod
    def letters(cls, page):
        p = cls()
        p.feed(page)
        return p.count

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        names = (a.get("class") or "").split()
        part = None
        if tag == "section" and "band" in names and "hero" not in names:
            part = a.get("id")
        elif tag == "section" and self.open and self.open[-1][0] == "article":
            part = a.get("id")
        elif "piece" in names:
            part = a.get("id")
        elif "steps" in names and len(self.before) == 2 and self.before[0][0] == "h3" and "key" in self.before[1][1]:
            part = "#%s+.key+.steps" % self.before[0][2]
        if part:
            self.count[part] = 0
        if tag not in self.VOID:
            self.open.append((tag, names, a.get("id"), part, self.before))
            self.before = []

    def handle_endtag(self, tag):
        while self.open:
            t, names, ident, _, before = self.open.pop()
            self.before = (before + [(t, names, ident)])[-2:]
            if t == tag:
                break

    def handle_data(self, data):
        n = len(re.sub(r"\s+", "", data))
        for _, _, _, part, _ in self.open:
            if part:
                self.count[part] += n


class Site:
    def __init__(self):
        with open(os.path.join(HERE, "content.json"), encoding="utf-8") as f:
            self.c = json.load(f)
        path = os.path.join(IMG, "manifest.json")
        self.manifest = {}
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                self.manifest = json.load(f)
        self.disc()
        self.optional()
        self.urls = {}
        self.missing = []
        self.used = set()
        self.asked = set()               # every picture from img/ that these pages ask for (not the icons)
        self.sizes = set()               # the sizes of the pictures that open large, for the stylesheet
        self.css_url = ""

    def disc(self):
        """{disc} in the words is the disc's size: the finished disc's, once the pictures have been taken from it
        (img/disc.json), and until then disc_bytes in content.json."""
        path = os.path.join(IMG, "disc.json")
        self.final = None
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                self.final = json.load(f)
        size = self.final["bytes"] if self.final else self.c["disc_bytes"]
        if size > 700 * 1024 * 1024:
            sys.exit("build: the disc is %d bytes, more than a 700 MB CD: \"%s\" isn't true" % (size, self.c["small"]["title"]))
        said = "%d MB" % (round(size / 1e7) * 10)
        for k, v in self.c["small"].items():
            self.c["small"][k] = v.replace("{disc}", said)

    def optional(self):
        """The features that may or may not be in this release (content.json's "optional"), each put in its place
        if it's on (true, or "disc" and the finished disc has it: img/disc.json); then the numbers of apps, in words,
        wherever the page says them, and the project's address, wherever it links to it ({project}: "project" in
        content.json, the one place that has it)."""
        c = self.c
        known = {k: v for k, v in c["optional"].items() if k != "_help"}
        for k in WITH:
            if k not in known:
                sys.exit("build: --with: %s? One of: %s" % (k, ", ".join(known)))
        has = (self.final or {}).get("has", [])
        for k, v in known.items():
            if v["on"] not in (True, False, "disc"):
                sys.exit('build: content.json: %s is on: %s? One of true, false, "disc"' % (k, v["on"]))
        self.on = [k for k, v in known.items() if v["on"] is True or k in WITH or (v["on"] == "disc" and k in has)]
        for k in self.on:
            v = known[k]
            if "app" in v:
                c["apps"].append(v["app"])
                next(g for g in c["more"]["groups"] if g["name"] == v["group"])["apps"].append(v["more"])
            if "wall" in v:
                c["minerale"]["wall"].append(v["wall"])
        # An app whose picture only a PowerBook can give: until it's in img/, it is among the others, with its icon.
        self.waiting = [a for a in c["apps"] if a.get("until") and a["shot"] not in self.manifest]
        for a in self.waiting:
            a["main"] = False
            next(g for g in c["more"]["groups"] if g["name"] == a["until"]["group"])["apps"].append(
                {"id": a["id"], "text": a["until"]["text"]})
        more = sum(len(g["apps"]) for g in c["more"]["groups"])
        others = [a["id"] for a in c["apps"] if not a.get("main")]
        if sorted(others) != sorted(x["id"] for g in c["more"]["groups"] for x in g["apps"]):
            sys.exit("build: the apps without a band of their own aren't the ones in more.groups")
        words = {"Apps": number(len(c["apps"])).capitalize(), "More": number(more).capitalize(), "project": c["project"]}
        self.apps_said = str(len(c["apps"]))                      # (the technical page's: every app of ours)

        swaps = {a: b for k in self.on for a, b in known[k].get("swap", {}).items()}
        found = set()

        def fill(o):
            if isinstance(o, str):
                for a, b in swaps.items():
                    if a in o:
                        found.add(a)
                        o = o.replace(a, b)
            if isinstance(o, dict):
                return {k: fill(v) for k, v in o.items()}
            if isinstance(o, list):
                return [fill(v) for v in o]
            return re.sub(r"\{(Apps|More|project)\}", lambda m: words[m.group(1)], o) if isinstance(o, str) else o
        self.c = fill(c)
        lost = [a for a in swaps if a not in found]
        if lost:
            sys.exit("build: a switch's words are no longer on the page: %s" % " | ".join(lost))

    # ---------------------------------------------------------------- files

    def publish(self, src, rel):
        """Copy a file to public/a/ with a content hash in its name; its URL."""
        if rel in self.urls:
            return self.urls[rel]
        with open(src, "rb") as f:
            digest = hashlib.sha256(f.read()).hexdigest()[:10]
        stem, ext = os.path.splitext(rel)
        dst = "a/%s.%s%s" % (stem, digest, ext)
        os.makedirs(os.path.dirname(os.path.join(OUT, dst)), exist_ok=True)
        shutil.copyfile(src, os.path.join(OUT, dst))
        self.urls[rel] = "/" + dst
        return self.urls[rel]

    def asset(self, rel):
        src = os.path.join(HERE, rel)
        if not os.path.exists(src):
            sys.exit("build: %s is missing" % os.path.relpath(src))
        return self.publish(src, rel)

    def img_url(self, name):
        return self.publish(os.path.join(IMG, name), "img/" + name)

    # ------------------------------------------------------------- pictures

    def picture(self, name, alt, sizes, eager=False, cls="shot", mode="light", dots=None, opens=None):
        """A screenshot or photograph from img/manifest.json: 1x and 2x JPEGs by width.
        The page is light throughout, so its Light shot; mode="dark" picks the Dark one,
        for the few places Dark is the point. opens: what a small one is of, in a few words; it then
        opens larger when it's clicked (enlarge())."""
        self.asked.add(name)
        m = self.manifest.get(name)
        if not m:
            self.missing.append(name)
            return ('<div class="%s placeholder" role="img" aria-label="%s"><span>To come: %s</span></div>'
                    % (cls, plain(alt), plain(alt)))
        self.used.add(name)
        w, h = m["w"], m["h"]
        if sizes == "auto":
            # Shown at its own 1x width where there's room, so a 1x screen (a G4's) takes the 1x file.
            sizes = "(min-width: %dpx) %dpx, 94vw" % (w + 60, w)
        how = 'fetchpriority="high" decoding="async"' if eager else 'loading="lazy" decoding="async"'

        def srcset(files):
            parts = ["%s %dw" % (self.img_url(files["1x"]), w)]
            if files.get("2x"):
                parts.append("%s %dw" % (self.img_url(files["2x"]), w * 2))
            return ", ".join(parts)
        files = m["dark"] if mode == "dark" and m.get("dark") else m["light"]
        one = ('<picture class="%s"><img src="%s" srcset="%s" sizes="%s" width="%d" height="%d" alt="%s" %s></picture>'
               % (cls, self.img_url(files["1x"]), srcset(files), sizes, w, h, plain(alt), how))
        k = re.sub(r"[^a-z0-9]+", "-", name.lower())
        two = bool(dots and mode == "light" and m.get("dark"))
        button, large = self.enlarge(name, k, opens, alt, two, int(re.search(r"(\d+)px,", sizes[sizes.index(")"):]).group(1))) if opens else ("", "")
        if not two:
            return '<div class="pic">%s%s</div>%s' % (one, button, large) if button else one
        # Two swatch dots under the picture, Light and Dark: a radio pair (no script), the
        # Dark picture hidden until its dot is picked, and lazy, so it isn't even fetched
        # until then. Browsers that can't swap show Light.
        dark = ('<picture class="%s shot-d"><img src="%s" srcset="%s" sizes="%s" width="%d" height="%d" alt="%s" loading="lazy" decoding="async"></picture>'
                % (cls, self.img_url(m["dark"]["1x"]), srcset(m["dark"]), sizes, w, h, plain(alt + ", in Dark")))
        return ('<div class="duo" role="radiogroup" aria-label="%s">'
                '<input type="radio" class="dot-in l" name="look-%s" id="look-%s-l" checked>'
                '<input type="radio" class="dot-in d" name="look-%s" id="look-%s-d">'
                '%s'
                '<div class="dots"><label class="dot dot-l" for="look-%s-l"><span class="vh">Light</span></label>'
                '<label class="dot dot-d" for="look-%s-d"><span class="vh">Dark</span></label></div>%s</div>'
                % (plain(dots + " appearance"), k, k, k, k,
                   ('<div class="pic">%s%s%s</div>' if button else "%s%s%s")
                   % (one.replace('<picture class="%s">' % cls, '<picture class="%s shot-l">' % cls, 1), dark, button), k, k, large))

    def enlarge(self, name, k, what, alt, two, wide):
        """A small picture opens larger when it's clicked: a clear button over it, and the large one in a popover, which
        Esc, a click anywhere and its own Close shut, with no script. A browser without popovers shows neither.
        The large one is the whole of what a close-up was cut from (tools/images.py, large()), or the picture's own 2x
        file. wide: how wide the small one is where there's room; one that's hardly smaller than its own size there opens
        in a narrow window only, as on a phone.
        Nothing of it is fetched until it opens: it's lazy; and a browser too old to know lazy pictures doesn't know the
        media feature "update" either, so it takes the small file, which the page has already."""
        m = self.manifest[name]
        opens = m.get("large") if name.startswith("x-") else name
        big = self.manifest.get(opens or "")
        if not big or big["w"] < 432:
            return "", ""
        self.sizes.add((big["w"], big["h"]))

        def pic(mode):
            return ('<picture%s><source media="(update)" srcset="%s"><img src="%s" width="%d" height="%d" alt="%s" loading="lazy" decoding="async"></picture>'
                    % (' class="b-%s"' % mode[0] if two else "", self.img_url((big.get(mode) or big["light"])["2x"]),
                       self.img_url(m[mode]["1x"]), big["w"], big["h"], plain(alt + (", in Dark" if mode == "dark" else ""))))
        return ('<button type="button" class="enl%s" popovertarget="big-%s" aria-label="Show larger: %s"></button>'
                % (" narrow" if big["w"] < 1.2 * wide else "", k, plain(what)),
                '<div class="large%s z%dx%d at%d" id="big-%s" popover role="dialog" aria-label="%s">'
                '<button type="button" class="shut" popovertarget="big-%s" popovertargetaction="hide">Close</button>'
                '<div class="pan">%s</div></div>'
                % (" win" if opens.replace("large-", "").startswith("app-") else "", big["w"], big["h"], m.get("at", 0), k, plain(what), k,
                   pic("light") + (pic("dark") if two else "")))

    def art(self, name, alt, w, h, cls="art", eager=False):
        how = "" if eager else ' loading="lazy" decoding="async"'
        if not os.path.exists(os.path.join(HERE, "art", name)):
            self.missing.append("art/" + name)
            return '<span class="%s placeholder-icon" role="img" aria-label="%s"></span>' % (cls, plain(alt))
        return '<img class="%s" src="%s" width="%d" height="%d" alt="%s"%s>' % (
            cls, self.asset("art/" + name), w, h, plain(alt), how)

    def icon(self, name, alt="", size=96, cls="app-icon", lazy=True):
        m = self.manifest.get("icon-" + name)
        if not m:
            self.missing.append("icon-" + name)
            return '<span class="%s placeholder-icon" aria-hidden="true"></span>' % cls
        how = ' loading="lazy" decoding="async"' if lazy else ""
        return '<img class="%s" src="%s" srcset="%s 1x, %s 2x" width="%d" height="%d" alt="%s"%s>' % (
            cls, self.img_url(m["light"]["1x"]), self.img_url(m["light"]["1x"]),
            self.img_url(m["light"]["2x"]), size, size, plain(alt), how)

    # ------------------------------------------------------------- sections

    def sharing(self, title, desc, path="/"):
        """For the live page: its address, and the picture and words a shared link shows."""
        m = self.manifest.get("share")
        if not LIVE or not m:
            return ""
        return "".join('%s\n' % x for x in (
            '<link rel="canonical" href="%s%s">' % (URL, path),
            '<meta property="og:type" content="website">', '<meta property="og:site_name" content="G4 Linux">',
            '<meta property="og:url" content="%s%s">' % (URL, path), '<meta property="og:title" content="%s">' % esc(title),
            '<meta property="og:description" content="%s">' % esc(desc),
            '<meta property="og:image" content="%s%s">' % (URL, self.img_url(m["light"]["1x"])),
            '<meta property="og:image:width" content="%d">' % m["w"], '<meta property="og:image:height" content="%d">' % m["h"],
            '<meta property="og:image:alt" content="%s">' % esc(self.c["meta"]["share_alt"]),
            '<meta name="twitter:card" content="summary_large_image">'))

    def head(self, home=True, title=None, desc=None, path=None, css=None):
        """css: a page with a stylesheet of its own besides style.css, which also has a Dark look: (its address, a class)."""
        c = self.c["meta"]
        return """<!doctype html>
<html lang="en-NZ">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
%(robots)s<title>%(title)s</title>
<meta name="description" content="%(desc)s">
%(looks)s
<link rel="icon" href="%(icon)s" type="image/svg+xml">
%(sharing)s<link rel="preload" href="%(font)s" as="font" type="font/woff2" crossorigin>
<link rel="stylesheet" href="%(css)s">
%(own)s</head>
<body%(cls)s>
""" % {"looks": '<meta name="color-scheme" content="light dark">\n<meta name="theme-color" content="#ffffff" media="(prefers-color-scheme: light)">\n'
                '<meta name="theme-color" content="#111113" media="(prefers-color-scheme: dark)">' if css else
                '<meta name="color-scheme" content="light">\n<meta name="theme-color" content="#ffffff">',
       "own": '<link rel="stylesheet" href="%s">\n' % css[0] if css else "", "cls": ' class="%s"' % css[1] if css else "",
       "title": esc(title or c["title"]), "desc": esc(desc or c["description"]),
       "robots": "" if LIVE else '<meta name="robots" content="noindex, nofollow">\n',
       "sharing": self.sharing(c["title"], c["description"]) if home else
                  '<link rel="canonical" href="%s%s">\n' % (URL, path) if LIVE and path else "",
       "icon": self.asset("art/favicon.svg"), "font": self.asset("fonts/inter-semibold.woff2"),
       "css": self.css_url}

    def nav(self, home="", at=None):
        """home="/" on a page that isn't the home page, whose links lead back to it. at: the address of the page itself."""
        c = self.c["nav"]
        links = "".join('<li><a href="%s#%s">%s</a></li>' % (home, esc(i), esc(t)) for i, t in c["links"])
        links += "".join('<li class="page"><a href="%s"%s>%s</a></li>' % (esc(i), ' aria-current="page"' if i == at else "", esc(t)) for i, t in c["pages"])
        return """<header class="nav">
<div class="nav-in">
<a class="brand" href="%s#top">%s<span>%s</span></a>
<nav aria-label="Main"><ul>%s</ul></nav>
<a class="pill small" href="%s#download">%s</a>
</div>
</header>
""" % (home, self.art("g4.svg", "G4", 31, 17, "mark", eager=True), esc(c["brand"]), links, home, esc(c["cta"]))

    def hero(self):
        c = self.c["hero"]
        return """<main id="top">
<section class="band hero light" id="hero" aria-labelledby="hero-title">
<p class="eyebrow up">%(eyebrow)s</p>
<h1 id="hero-title" class="up"><span class="minerale">%(title)s</span><span class="sub">%(sub)s</span></h1>
<div class="powerbook duo" role="radiogroup" aria-label="The desktop's appearance">
<input type="radio" class="dot-in l" name="look-hero" id="look-hero-l" checked>
<input type="radio" class="dot-in d" name="look-hero" id="look-hero-d">
<div class="lid"><div class="screen">%(shot)s</div></div>
<div class="hinge"></div>
<div class="base"></div>
%(dots)s
</div>
<p class="hero-line up2">%(line)s</p>
<p class="ctas up2"><a class="pill" href="#download">%(cta)s</a> <a class="more" href="#one">%(more)s</a></p>
</section>
""" % {"eyebrow": inline(c["eyebrow"]), "title": inline(c["title"]), "sub": inline(c["sub"]),
       "shot": self.hero_shot(c), "dots": self.hero_dots(c),
       "line": inline(c["line"]), "cta": esc(c["cta"]), "more": esc(c["more"])}

    def hero_shot(self, c):
        """The hero's screen: the Light picture, and the Dark one beside it, hidden (and
        unfetched) until the dots under the PowerBook pick it. The dots sit outside the
        screen, so their radios come first in .powerbook (for :checked ~)."""
        # (its 1x file made at the size it's shown on a G4's 1024-wide screen: 848 px; sizes to match)
        light = self.picture(c["shot"], c["alt"], HERO_SIZES, eager=True, cls="screen-shot shot-l")
        m = self.manifest.get(c["shot"])
        if not m or not m.get("dark"):
            return light
        w, h = m["w"], m["h"]
        return light + ('<picture class="screen-shot shot-d"><img src="%s" srcset="%s %dw, %s %dw" sizes="%s" '
                        'width="%d" height="%d" alt="%s" loading="lazy" decoding="async"></picture>'
                        % (self.img_url(m["dark"]["1x"]), self.img_url(m["dark"]["1x"]), w, self.img_url(m["dark"]["2x"]), w * 2,
                           HERO_SIZES, w, h, plain(c["alt"] + ", in Dark")))

    def hero_dots(self, c):
        m = self.manifest.get(c["shot"])
        if not m or not m.get("dark"):
            return ""
        return ('<div class="dots"><label class="dot dot-l" for="look-hero-l"><span class="vh">Light</span></label>'
                '<label class="dot dot-d" for="look-hero-d"><span class="vh">Dark</span></label></div>')

    def head_block(self, s, tag="h2", minor=False):
        """Eyebrow, headline and intro: the start of most bands."""
        out = []
        if s.get("icon"):
            out.append(self.icon(s["icon"], "", 96))
        if s.get("eyebrow"):
            out.append('<p class="eyebrow rv">%s</p>' % inline(s["eyebrow"]))
        out.append('<%s class="rv%s">%s</%s>' % (tag, " minor" if minor else "", inline(s["title"]), tag))
        if s.get("intro"):
            out.append('<p class="intro rv">%s</p>' % inline(s["intro"]))
        return "\n".join(out)

    def tiles(self, points, cls="tiles"):
        items = []
        for p in points:
            stat = '<p class="stat">%s</p>' % inline(p["stat"]) if p.get("stat") else ""
            title = '<h3>%s</h3>' % inline(p["title"]) if p.get("title") else ""
            pic = self.detail(p.get("shot"), p.get("alt") or plain(p.get("title", "")), plain(p.get("title", "")))
            items.append('<li class="tile rv">%s%s%s<p>%s</p></li>' % (pic, stat, title, inline(p["text"])))
        return '<ul class="%s n%d">%s</ul>' % (cls, len(points), "".join(items))

    def detail(self, name, alt, label, cls="tile-shot"):
        """A feature's own picture: a tight 2x crop of just the part that matters (tools/crops.json),
        16:10, small and lazy, with the Light and Dark dots when it has a Dark shot."""
        if not name:
            return ""
        return self.picture(name, alt, "(min-width: 1000px) 340px, (min-width: 640px) 44vw, 88vw", cls=cls, dots=label,
                            opens=label or plain(alt))

    def film(self):
        """The film: a still of it with a play button, which is a link. The page has no scripts and loads nothing of
        anybody else's, so the film plays at its own address."""
        s = self.c["film"]
        return """<section class="band light" id="film">
<div class="wrap">
%s
<a class="film rv" href="%s">%s<span class="play" aria-hidden="true"></span></a>
<p class="ctas rv"><a class="more" href="%s">%s</a></p>
</div>
</section>
""" % (self.head_block(s, minor=True), esc(s["at"]), self.picture(s["shot"], s["alt"], "auto", cls="still"), esc(s["at"]), esc(s["play"]))

    def one(self):
        s = self.c["one"]
        layers = "".join('<li class="rv"><span>%s</span>%s</li>' % (inline(t), inline(d)) for t, d in s["layers"])
        return """<section class="band light" id="one">
<div class="wrap">
%s
<ol class="layers" aria-label="%s">%s</ol>
<p class="voice rv">%s</p>
</div>
</section>
""" % (self.head_block(s, minor=True), esc(s["layers_label"]), layers, inline(s["voice"]))

    def minerale(self):
        s = self.c["minerale"]
        rows = []
        for i, r in enumerate(s["rows"]):
            rows.append("""<article class="row %s" id="%s">
<div class="row-text">
<h3 class="rv">%s</h3>
<p class="rv">%s</p>
%s
</div>
<div class="row-pic">%s</div>
</article>""" % ("flip" if i % 2 else "", esc(r["id"]), inline(r["title"]),
                  inline(r["text"]), self.detail(r.get("detail"), r.get("detail_alt", ""), plain(r.get("detail_alt", "")), cls="row-detail"),
                  self.picture(r["shot"], r["alt"], "(min-width: 1000px) 620px, 92vw", cls="row-shot",
                                                  dots=None if r["id"] == "appearance" else plain(r["title"]) + "'s",
                                                  opens=plain(r["title"]))))
        wall = "".join('<li class="rv">%s<h4>%s</h4><p>%s</p></li>'
                       % (self.detail(t.get("shot"), t.get("alt") or plain(t["title"]), plain(t["title"]), cls="wall-shot"),
                          inline(t["title"]), inline(t["text"]))
                       for t in s["wall"])
        return """<section class="band light" id="minerale">
<div class="wrap">
%s
</div>
<div class="wide">%s</div>
</section>
<section class="band grey rows" id="desktop">
<div class="wrap">
%s
</div>
</section>
<section class="band light" id="everything">
<div class="wrap">
<h2 class="rv minor">%s</h2>
<ul class="wall">%s</ul>
</div>
</section>
""" % (self.head_block(s), self.picture(s["shot"], s["alt"], "auto", cls="desk-shot", dots="Minerale's", opens="Minerale"),
       "\n".join(rows), inline(s["wall_title"]), wall)

    def access(self):
        s = self.c["access"]
        return """<section class="band light" id="access">
<div class="wrap">
%s
%s
</div>
</section>
""" % (self.head_block(s, minor=True), self.tiles(s["points"]))

    @staticmethod
    def stats(points, cls="stats"):
        return '<ul class="%s">%s</ul>' % (cls, "".join(
            '<li class="rv"><p class="big">%s</p><p>%s</p></li>' % (inline(x["stat"]), inline(x["text"])) for x in points))

    def speed(self):
        """The newest update's figures and two graphs, from what was measured (timings.csv): /speed has all of them."""
        s, w = dict(self.c["speed"]), self.speed_words()
        s["intro"] = s["intro"].replace("{last}", w.name(w.last).lower().replace(" ", "\u00a0"))
        stats = []
        for x in s["stats"]:
            before, now, unit, was, _ = w.ends(*x["of"])
            stats.append({"stat": "%s %s" % (now, x.get("unit", unit)), "text": x["text"].replace("{before}", before).replace("{from}", (was[0].lower() + was[1:]).replace(" ", "\u00a0"))})
        notes = "".join('<li id="note-%d">%s</li>' % (i + 1, inline(n)) for i, n in enumerate(s["notes"]))
        return """<section class="band grey" id="speed">
<div class="wrap">
%s
%s
<div class="graphs">%s</div>
<p class="fine rv">%s</p>
<p class="ctas"><a class="more" href="%s">%s</a></p>
<p class="voice rv">%s</p>
<ol class="notes">%s</ol>
</div>
</section>
""" % (self.head_block(s, minor=True), self.stats(stats, "stats four"), "".join(w.pick(a, m, table=False) for a, m in s["graphs"]), inline(s["line"]),
       esc(s["link"][1]), esc(s["link"][0]), inline(s["voice"]), notes)

    def quicker(self):
        """What the same G4 does quicker with our changes than without them: numbers a person can feel."""
        s = self.c["quicker"]
        return """<section class="band light" id="quicker">
<div class="wrap">
%s
%s
<p class="fine rv">%s</p>
</div>
</section>
""" % (self.head_block(s, minor=True), self.stats(s["stats"], "stats six"), inline(s["line"]))

    def apps_intro(self):
        s = self.c["apps_intro"]
        grid = "".join('<li><a href="#app-%s">%s<span>%s</span></a></li>'
                       % (esc(a["id"]), self.icon(a["icon"], "", 64, "grid-icon"), esc(a["name"]))
                       for a in self.c["apps"])
        return """<section class="band light" id="apps">
<div class="wrap">
%s
<ul class="app-grid">%s</ul>
</div>
</section>
""" % (self.head_block(s, minor=True), grid)

    def app(self, a, i):
        tone = "light" if i % 2 == 0 else "grey"
        shot = self.picture(a["shot"], a["alt"], "auto", cls="app-shot", mode=a.get("mode", "light"), dots=a["name"], opens=a["name"])
        return """<section class="band %s app" id="app-%s" aria-labelledby="t-%s">
<div class="wrap">
%s
<p class="eyebrow rv">%s</p>
<h2 id="t-%s" class="rv">%s</h2>
<p class="intro rv">%s</p>
</div>
<div class="wide">%s</div>
<div class="wrap">%s</div>
</section>
""" % (tone, esc(a["id"]), esc(a["id"]), self.icon(a["icon"], "", 96), esc(a["name"]),
       esc(a["id"]), inline(a["title"]), inline(a["intro"]), shot, self.tiles(a["points"]))

    def more(self):
        """Everything else: the apps without a band of their own, grouped, each with its icon,
        its name, one sentence and its own small picture."""
        s = self.c["more"]
        apps = {a["id"]: a for a in self.c["apps"]}
        groups = []
        for g in s["groups"]:
            items = []
            for it in g["apps"]:
                a = apps[it["id"]]
                pic = (self.detail(it["shot"], it["alt"], plain(a["name"]), cls="more-shot") if it.get("shot")
                       else '<div class="more-shot more-big">%s</div>' % self.icon(a["icon"], "", 96, "big-icon"))
                items.append('<li class="rv" id="app-%s">%s<div class="more-name">%s<h4>%s</h4></div><p>%s</p></li>'
                             % (esc(a["id"]), pic,
                                self.icon(a["icon"], "", 40, "more-icon") if it.get("shot") else "", esc(a["name"]), inline(it["text"])))
            groups.append('<div class="more-group"><h3 class="rv">%s</h3><ul class="more-grid">%s</ul></div>'
                          % (esc(g["name"]), "".join(items)))
        return """<section class="band light" id="more">
<div class="wrap">
%s
%s
</div>
</section>
""" % (self.head_block(s, minor=True), "\n".join(groups))

    def tasman(self):
        s = self.c["tasman"]
        items = []
        for w in s["walls"]:
            credit = esc(w["by"])
            if w.get("licence"):
                credit += ', <a href="%s">%s</a>' % (esc(w["licence_url"]), esc(w["licence"]))
            items.append('<li class="%s">%s<p><strong>%s</strong><span>%s</span></p></li>' % (
                "lead" if w.get("lead") else "", self.picture(w["img"], w["place"],
                "(min-width: 1000px) %s, 92vw" % ("980px" if w.get("lead") else "320px"), cls="wall-pic"),
                esc(w["place"]), credit))
        return """<section class="band light" id="tasman">
<div class="wrap">
%s
<ul class="walls">%s</ul>
<p class="fine rv">%s</p>
</div>
</section>
""" % (self.head_block(s), "".join(items), inline(s["note"]))

    def every(self):
        s = self.c["every"]
        items = "".join('<li class="rv">%s<h3>%s</h3><p class="years">%s</p><p>%s</p></li>' % (
            self.art(m["art"], m["alt"], m["w"], m["h"], "machine"), esc(m["name"]), esc(m["years"]), inline(m["text"]))
            for m in s["machines"])
        # (id="macs": where notes of earlier releases link to)
        return """<section class="band grey" id="every">
<a id="macs"></a>
<div class="wrap">
%s
<ul class="machines">%s</ul>
<p class="fine rv">%s</p>
<p class="voice rv">%s</p>
</div>
</section>
""" % (self.head_block(s), items, inline(s["note"]), inline(s["voice"]))

    def small(self):
        s = self.c["small"]
        return """<section class="band light" id="small">
<div class="wrap split">
<div>%s</div>
<div class="cd">%s<p class="cd-size"><span>%s</span>%s</p></div>
</div>
</section>
""" % (self.head_block(s), self.art("cd.svg", s["alt"], 360, 360, "cd-art"), inline(s["stat"]), inline(s["stat_label"]))

    def classic(self):
        """Coming next: the words beside a drawing, as Small has, then its points as tiles."""
        s = self.c["classic"]
        return """<section class="band grey" id="classic">
<div class="wrap split">
<div>%s</div>
<div class="cd">%s</div>
</div>
<div class="wrap">%s</div>
</section>
""" % (self.head_block(s), self.art(s["art"], s["alt"], 320, 200, "classic-art"), self.tiles(s["points"]))

    def feature(self, key, tone):
        s = self.c[key]
        return """<section class="band %s" id="%s">
<div class="wrap">
%s
</div>
<div class="wide">%s</div>
<div class="wrap">%s</div>
</section>
""" % (tone, esc(s["id"]), self.head_block(s),
       self.picture(s["shot"], s["alt"], "auto", cls="app-shot", dots=s["eyebrow"], opens=s["eyebrow"]),
       self.tiles(s["points"]) if s.get("points") else "")

    def ways(self, s):
        """How to start a G4 from what was downloaded: a card for each way, its steps numbered; under the shorter
        one, what comes then."""
        stick, disc = ('<div class="way rv"><h3>%s</h3><p class="way-line">%s</p><ol>%s</ol></div>'
                       % (inline(w["name"]), inline(w["line"]), "".join("<li>%s</li>" % inline(x) for x in w["steps"]))
                       for w in s["ways"])
        then = '<div class="way then rv"><h3>%s</h3><p>%s</p></div>' % (inline(s["ways_then"]["name"]), inline(s["ways_then"]["line"]))
        return '<div class="ways" id="start"><div class="way-col">%s</div><div class="way-col">%s%s</div></div>' % (stick, disc, then)

    def download(self):
        s = self.c["download"]
        return """<section class="band grey closing" id="download">
<div class="wrap">
%s
<p class="ctas rv"><a class="pill big" href="%s">%s</a> <a class="more" href="%s">%s</a></p>
%s
%s
</div>
</section>
""" % (self.head_block(s), esc(s["href"]), esc(s["cta"]), esc(s["more_href"]), esc(s["more"]), self.ways(s),
       "\n".join('<p class="fine rv">%s</p>' % inline(x) for x in s["small"]))

    @staticmethod
    def sponsors():
        """sponsors.json, which tools/sponsors.py writes: whether GitHub shows the sponsors' page yet, and who is on it."""
        with open(os.path.join(HERE, "sponsors.json"), encoding="utf-8") as f:
            return json.load(f)

    def give_button(self):
        """The button to the sponsors' page on GitHub; until GitHub shows that, the same shape that says when, and leads nowhere."""
        c = self.c["contribute"]
        if self.sponsors()["open"]:
            return '<a class="pill big" href="%s">%s</a>' % (esc(c["href"]), esc(c["cta"])), ""
        return '<span class="pill big wait">%s</span>' % esc(c["wait"]), '<p class="fine soon">%s</p>' % inline(c["wait_why"])

    def contribute(self):
        """The home page's last part: how to help, with money and without."""
        s = self.c["contribute"]
        button, why = self.give_button()
        return """<section class="band light" id="contribute">
<div class="wrap">
%s
<p class="ctas rv">%s <a class="more" href="/thanks">%s</a></p>
%s
<p class="voice rv">%s</p>
%s
</div>
</section>
</main>
""" % (self.head_block(s), button, esc(s["more"]), why, inline(s["without"]), self.tiles(s["points"]))

    def give(self, home):
        """The small button that floats at the corner of every page and leads to the home page's part about it."""
        return '<a class="give" href="%s#contribute">%s%s</a>\n' % (home, self.art("heart.svg", "", 18, 18, "heart", eager=True), esc(self.c["contribute"]["float"]))

    def footer(self, home="/", give=True):
        s = self.c["footer"]
        cols = "".join('<div><h4>%s</h4><p>%s</p></div>' % (esc(t), inline(x)) for t, x in s["credits"])
        lines = "".join("<p>%s</p>" % inline(x) for x in s["lines"] + ([] if LIVE else s["preview"]))
        return """<footer class="foot">
<div class="wrap">
<div class="credits">%s</div>
<div class="legal">%s %s</div>
</div>
%s</footer>
%s</body>
</html>
""" % (cols, self.art("g4.svg", "G4 Linux", 31, 17, "mark"), lines,
               DOT if LIVE else "", self.give(home) if give else "")

    # ---------------------------------------------------------------- build

    def history(self):
        """Every release and update, newest first: site/data/release.json, which site/tools/release.py brings up to date. Each at
        the project's address as it is now (content.json's "project"), and with "when", the day it came out in New Zealand."""
        path = os.path.join(HERE, "..", "data", "release.json")
        history = []
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                history = json.load(f).get("history") or []
        for h in history:
            h["url"] = re.sub(r"^https://github\.com/[^/]+/[^/]+", self.c["project"], h["url"])
            h["when"] = datetime.datetime.fromisoformat(h["published"].replace("Z", "+00:00")).astimezone(ZoneInfo("Pacific/Auckland"))
        return history

    def releases(self):
        """/releases: every release and update, newest first, each one's name a link to its notes on GitHub. The old
        site had this address, and what links to it still lands (#v2026.12.5)."""
        c = self.c["releases"]
        rows = []
        for h in self.history():
            rows.append('<li id="v%s%s"><h3><a href="%s">%s</a></h3><p><time datetime="%s">%d %s</time></p></li>' % (
                esc(h["version"]), "-%d" % h["update"] if h.get("update") else "", esc(h["url"]), esc(h["name"]),
                esc(h["published"]), h["when"].day, h["when"].strftime("%B %Y")))
        return self.head(home=False, title=c["title"], desc=c["description"], path="/releases") + self.nav("/") + (
            '<main id="top"><section class="band light" id="releases"><div class="wrap">\n<h1 class="page">%s</h1>\n<p class="intro">%s</p>\n'
            '<ul class="rels">\n%s\n</ul>\n<p class="fine">%s</p>\n</div></section></main>\n'
            % (inline(c["headline"]), inline(c["intro"]), "\n".join(rows), inline(c["note"]))) + self.footer()

    def thanks(self):
        """/thanks: the sponsors who are public on GitHub (sponsors.json: tools/sponsors.py), and the models whose owners helped."""
        c = self.c["thanks"]
        names, (button, why) = self.sponsors()["names"], self.give_button()
        rows = ['<li><h3><a href="https://github.com/%s">%s</a></h3></li>' % (esc(n), esc(n)) for n in names]
        return self.head(home=False, title=c["title"], desc=c["description"], path="/thanks") + self.nav("/") + (
            '<main id="top"><section class="band light"><div class="wrap">\n<h1 class="page">%s</h1>\n<p class="intro">%s</p>\n%s\n<p class="ctas">%s</p>\n%s\n<p class="fine">%s</p>\n'
            '</div></section>\n<section class="band grey"><div class="wrap">\n<h2>%s</h2>\n<p class="intro">%s</p>\n<ul class="rels">\n%s\n</ul>\n'
            '<p class="fine">%s</p>\n</div></section></main>\n'
            % (inline(c["headline"]), inline(c["intro"]), '<ul class="rels">\n%s\n</ul>' % "\n".join(rows) if rows else '<p class="intro">%s</p>' % inline(c["none"]),
               button, why, inline(c["how"]), inline(c["helped"]), inline(c["helped_intro"]), "\n".join("<li><h3>%s</h3></li>" % esc(m) for m in c["models"]),
               inline(c["note"]))) + self.footer(give=False)

    def technical(self):
        """/technical: what was done for the G4 at each level, for people who work on 32-bit PowerPC. Its words are
        technical.md, and technical.py makes them into a page."""
        c = self.c["technical"]
        with open(os.path.join(HERE, "technical.md"), encoding="utf-8") as f:
            contents, title, opening, body = Technical(f.read().replace("{Apps}", self.apps_said), self.c["project"], c["leads"]).html()
        side = "".join('<li><a href="#%s">%s</a></li>' % (i, t) for i, t, _ in contents)
        index = "".join('<li><a href="#%s">%s</a>%s</li>' % (i, t, "<ul>%s</ul>" % "".join('<li><a href="#%s">%s</a></li>' % x for x in items) if items else "")
                        for i, t, items in contents)
        css = self.reading_css()
        return self.head(home=False, title=c["title"], desc=c["description"], path="/technical", css=(css, "tech")) + self.nav("/", at="/technical") + """<main id="top" class="tech-in">
<nav class="side" aria-label="Sections"><ul>%s</ul></nav>
<article>
<h1>%s</h1>
%s
<details class="index"><summary>%s</summary><ul class="cols">%s</ul></details>
%s
</article>
</main>
""" % (side, title, opening, esc(c["contents"]), index, re.sub(r"(<section id=\"what-bought-the-most\".*?</h2>\n)", lambda m: m.group(1) + "<p class=\"key\">%s</p>\n" % inline(c["bars"]), body, count=1, flags=re.S)) + self.footer()

    def steps_words(self):
        with open(os.path.join(HERE, "steps.md"), encoding="utf-8") as f:
            return Steps(f.read(), [h for h in self.history() if h["version"] == self.c["steps"]["version"]], inline)

    def steps(self):
        """/steps: every step forward since this release, update by update. Its words are steps.md, and steps.py makes them
        into a page. It looks as /technical does, without the sections' names beside the text."""
        c, words = self.c["steps"], self.steps_words()
        for n in words.missing():
            print("build: steps.md has no lines for update %d yet" % n, file=sys.stderr)
        css = self.reading_css()
        return self.head(home=False, title=c["title"], desc=c["description"], path="/steps", css=(css, "tech")) + self.nav("/", at="/steps") + (
            '<main id="top" class="tech-in one">\n<article>\n%s\n</article>\n</main>\n' % words.html()) + self.footer()

    def speed_words(self):
        rows = speed.read(speed.CSV)
        speed.check(rows, "timings.csv")
        with open(os.path.join(HERE, "speed.md"), encoding="utf-8") as f:
            return speed.Speed(rows, f.read(), [h for h in self.history() if h["version"] == self.c["measured"]["version"]], inline, esc)

    def measured(self):
        """/speed and the pages under it: every time that was measured, as graphs. The figures are timings.csv and the words speed.md;
        speed.py makes them into pages, in /technical's looks. {the file's name: the page}"""
        c, words, out = self.c["measured"], self.speed_words(), {}
        css = self.reading_css()
        for at, (name, body) in words.pages().items():
            title = c["title"] if at == "/speed" else c["under"] % name
            out[at[1:] + ".html"] = self.head(home=False, title=title, desc=c["description"], path=at, css=(css, "tech")) + self.nav("/", at=at) + (
                '<main id="top" class="tech-in one">\n<article class="%s">\n%s\n</article>\n</main>\n' % ("speed" if at == "/speed" else "speed parts", body)) + self.footer()
        if words.waiting:
            print("build: timings.csv: %d values wait for their update to be out" % words.waiting, file=sys.stderr)
        return out

    def page(self):
        parts = [self.head(), self.nav(), self.hero(), self.film(), self.one(), self.minerale(), self.access(), self.speed(),
                 self.quicker(), self.apps_intro()]
        # The apps with a story of their own get a band each; the rest, grouped, share one.
        parts += [self.app(a, i) for i, a in enumerate(a for a in self.c["apps"] if a.get("main"))]
        parts += [self.more(), self.tasman(), self.every(), self.small(), self.feature("update", "light")]
        # (Classic's band, self.classic(), waits until Classic is really next: content.json has its words.)
        parts += [self.download(), self.contribute(), self.footer(home="")]
        return "".join(parts)

    @staticmethod
    def heights():
        """How tall each part of the long pages is, as measured (tools/band-heights.mjs: band-heights.json)."""
        path = os.path.join(HERE, "tools", "band-heights.json")
        return json.load(open(path)) if os.path.exists(path) else {}

    def band_sizes(self):
        """Each band's own height, for content-visibility's estimate: links to a band further down then land where they
        should, though the bands between them haven't been laid out. At the G4's 1024-wide screen and up to 1199, and at
        1440 for wider."""
        sizes, out = self.heights(), []
        for media, key in (("(min-width: 735px) and (max-width: 1199px)", "1024"), ("(min-width: 1200px)", "1440")):
            rules = "".join("#%s{contain-intrinsic-size:auto %dpx}" % (i, h) for i, h in sorted(sizes.get(key, {}).items()))
            if rules:
                out.append("@media %s{%s}" % (media, rules))
        return "\n/* the bands' measured heights (band-heights.json) */\n" + "\n".join(out) + "\n" if out else ""

    def reading_css(self):
        """technical.css, for the pages to read, with the measured heights of the sections of /technical and /steps. (A name
        that both had would need the page's own as well: check_heights() refuses it.)"""
        with open(os.path.join(HERE, "technical.css"), encoding="utf-8") as f:
            css = f.read()
        # (a name that begins with a figure, "3d-from-the-chip", is written "\33 d-from-the-chip" in CSS)
        named = lambda key: key if key.startswith("#") else "#" + re.sub(r"^(\d)", r"\\3\1 ", key)
        rules = "".join("%s{contain-intrinsic-size:auto %spx}" % (named(key), h)
                        for page in ("technical", "steps") for key, h in self.heights().get(page, {}).items())
        os.makedirs(os.path.join(OUT, "a"), exist_ok=True)
        tmp = os.path.join(OUT, "a", ".technical.css")
        with open(tmp, "w", encoding="utf-8") as f:
            f.write(css + "\n/* the sections' measured heights (band-heights.json) */\n@media screen and (min-width: 804px){%s}\n" % rules)
        name = self.publish(tmp, "technical.css")
        os.remove(tmp)
        return name

    def check_heights(self, pages):
        """The measured heights are of the words as they stand: a part that has none, or whose words have since changed by
        more than two lines or so, is named. The live site isn't made until they have been measured again."""
        kept, stale = self.heights(), []
        both = set(kept.get("technical", {})) & set(kept.get("steps", {}))
        if both:
            sys.exit("build: /technical and /steps both have a section %s: one of them needs another name" % ", ".join(sorted(both)))
        for page, key in (("index.html", "1024"), ("technical.html", "technical"), ("steps.html", "steps")):
            for part, n in Parts.letters(pages[page]).items():
                was, tall = kept.get("letters", {}).get(key, {}).get(part), kept.get(key, {}).get(part)
                if not was or not tall:
                    stale.append("%s: %s has never been measured" % (page, part))
                elif tall * abs(n - was) / was > 60:
                    stale.append("%s: %s had %d letters when it was measured, and has %d" % (page, part, was, n))
        if stale:
            print("build: " + "\nbuild: ".join(stale), file=sys.stderr)
            say = "how tall the parts of the pages are has to be measured again: node site/tasman/tools/band-heights.mjs (its first lines say how)"
            if LIVE:
                sys.exit("build: --live: " + say)
            print("build: " + say, file=sys.stderr)

    def large_sizes(self):
        """The size of each picture that opens large, as a class (no size can be in the markup: enlarge())."""
        return "\n/* the large pictures' own sizes, at 1x */\n" + "".join(
            ".z%dx%d{--w:%d;--h:%d}" % (w, h, w, h) for w, h in sorted(self.sizes)) + "\n"

    @staticmethod
    def check():
        """What the page must never have: the company's name or the release's working name (in any published file or its
        name), another system held up beside this one, script, or a style in the markup, which the site's own rules
        (vercel.json) would refuse. (PowerPC Ports' address, in their credit, is theirs as it is.)"""
        bad = []
        for r, _, names in os.walk(OUT):
            for n in names:
                path = os.path.join(r, n)
                rel = os.path.relpath(path, OUT)
                with open(path, "rb") as f:
                    data = f.read()
                for word in (b"apple", b"catalina"):
                    if word in rel.lower().encode() or word in data.lower():
                        bad.append("%s: has \"%s\"" % (rel, word.decode()))
                if n.endswith((".html", ".css", ".svg", ".txt")):
                    said = data.replace(b"codeberg.org/macos-powerpc", b"")
                    if rel.startswith("speed"):  # (a measured value may look like a version: only there, and only where values stand)
                        said = re.sub(rb"(?<=>)[\d.,]+(?=[ <])|\([\d.,]+ to [\d.,]+\)|(?<=: )[\d.,]+(?= )", b"", said)
                    for m in set(re.findall(rb"macos|\b10\.15\b|leopard|\bfinder\b|safari|itunes|\bg4-[a-z0-9]{4}-[a-z0-9]{4}\b", said.lower())):
                        bad.append("%s: has \"%s\"" % (rel, m.decode()))
                if n.endswith(".html"):
                    for what, pattern in (("a script", rb"<script|\son\w+=\""), ("a style in the markup", rb"<style|\sstyle=\""),
                                          ("a possessive Mac", rb"\byour Macs?\b|\bMacs\b|\bMac's\b")):
                        if re.search(pattern, data):
                            bad.append("%s: has %s" % (rel, what))
        if bad:
            sys.exit("build: " + "\nbuild: ".join(bad))

    def build(self):
        if os.path.isdir(OUT):
            shutil.rmtree(OUT)
        os.makedirs(OUT)
        self.css_url = "@stylesheet@"        # (its name has its contents' hash, and those need the pages: put in at the end)
        index = self.page()
        # The stylesheet names the font by its path here: give it the published one.
        with open(os.path.join(HERE, "style.css"), encoding="utf-8") as f:
            css = f.read()
        css = css.replace('url("fonts/inter-semibold.woff2")', 'url("%s")' % self.asset("fonts/inter-semibold.woff2"))
        css += self.band_sizes() + self.large_sizes()
        os.makedirs(os.path.join(OUT, "a"), exist_ok=True)
        tmp = os.path.join(OUT, "a", ".style.css")
        with open(tmp, "w", encoding="utf-8") as f:
            f.write(css)
        stylesheet = self.publish(tmp, "style.css")
        os.remove(tmp)
        # The photographs' own page (originals, licences, sharing): /pictures, linked from the footer.
        with open(os.path.join(HERE, "pictures.html"), encoding="utf-8") as f:
            pictures = f.read()
        pictures = (pictures.replace("/favicon.svg", self.asset("art/favicon.svg"))
                    .replace("/pictures.css", self.publish(os.path.join(HERE, "pictures.css"), "pictures.css")))
        if LIVE:
            pictures = pictures.replace('<link rel="icon"', '<link rel="canonical" href="%s/pictures">\n<link rel="icon"' % URL, 1).replace("</body>", DOT + "</body>", 1)
        else:
            pictures = pictures.replace("<title>", '<meta name="robots" content="noindex, nofollow">\n<title>', 1)
        pages = {"index.html": index, "pictures.html": pictures, "releases.html": self.releases(), "technical.html": self.technical(),
                 "steps.html": self.steps(), "thanks.html": self.thanks(), **self.measured()}
        pages["404.html"] = self.head(home=False) + self.nav("/") + (
            '<main id="top"><section class="band light"><div class="wrap"><h2>Not here.</h2><p class="intro">'
            '<a href="/">Back to G4 Linux 27</a></p></div></section></main></body></html>\n')
        if LIVE:
            pages["robots.txt"] = "User-agent: *\nAllow: /\nSitemap: %s/sitemap.xml\n" % URL
            pages["sitemap.xml"] = ('<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">'
                                    '<url><loc>%s/</loc></url><url><loc>%s/pictures</loc></url>'
                                    '<url><loc>%s/technical</loc></url><url><loc>%s/steps</loc></url>'
                                    '<url><loc>%s/releases</loc></url><url><loc>%s/thanks</loc></url>%s</urlset>\n' % (URL, URL, URL, URL, URL, URL, "".join(
                                        "<url><loc>%s/%s</loc></url>" % (URL, n[:-5]) for n in pages if n.startswith("speed"))))
        else:
            pages["robots.txt"] = "User-agent: *\nDisallow: /\n"
        for name, text in pages.items():
            if not LIVE:                     # (so that the preview's links work on any small server, which knows only files)
                text = re.sub(r'href="/(%s)(?=["#])' % "|".join(n[:-5] for n in pages if n.endswith(".html") and n not in ("index.html", "404.html")),
                              r'href="/\1.html', text)
            os.makedirs(os.path.dirname(os.path.join(OUT, name)), exist_ok=True)
            with open(os.path.join(OUT, name), "w", encoding="utf-8") as f:
                f.write(text.replace(self.css_url, stylesheet))
        self.check()
        self.check_heights(pages)
        for name in sorted(set(self.missing)):
            print("build: not made yet: %s" % name, file=sys.stderr)
        if self.on:
            print("build: with %s" % ", ".join(self.on))
        for a in self.waiting:
            print("build: %s is among the other apps, with no band of its own, until img/ has %s" % (a["name"], a["shot"]))
        if LIVE:
            print("".join("build: confirm first: %s\n" % x for x in self.c["_confirm"]), end="", file=sys.stderr)
        if LIVE and self.missing:
            sys.exit("build: --live: %d pictures are still to come" % len(set(self.missing)))
        if LIVE and not self.final:
            sys.exit("build: --live: these pictures aren't the finished disc's: tools/final.py takes them all from it")
        total = sum(os.path.getsize(os.path.join(r, n)) for r, _, fs in os.walk(OUT) for n in fs)
        print("build: site/tasman/%s ready: %d KB in all; index.html %d KB; %d pictures, %d to make"
              % (os.path.basename(OUT), total // 1024, len(index.encode()) // 1024, len(self.used), len(set(self.missing))))
        if INTO:
            self.into(INTO)

    @staticmethod
    def into(folder):
        """This page set in the place of the live site's own pages, in the folder site/build.py has just made."""
        folder = os.path.abspath(folder)
        if not LIVE or not all(os.path.exists(os.path.join(folder, n)) for n in ("store.conf", "index.html", "a")):
            sys.exit("build: --into goes with --live, and a folder that site/build.py has just made: %s isn't one" % folder)
        share = os.path.join(IMG, "share.jpg")
        if not os.path.exists(share):
            sys.exit("build: --into: img/share.jpg isn't made yet (tools/images.py)")
        shutil.rmtree(os.path.join(folder, "a"))
        shutil.copytree(OUT, folder, dirs_exist_ok=True)
        # At the addresses these have always had, for what already links to them (and for a phone's home screen).
        for name in os.listdir(folder):
            if name.endswith("touch-icon.png"):
                shutil.copyfile(os.path.join(HERE, "art", "touch.png"), os.path.join(folder, name))
        shutil.copyfile(os.path.join(HERE, "art", "favicon.svg"), os.path.join(folder, "favicon.svg"))
        shutil.copyfile(share, os.path.join(folder, "og.jpg"))
        print("build: in %s: %s" % (folder, " ".join(sorted(os.listdir(folder)))))


    def pictures(self):
        """--pictures: the name of each picture these pages ask for, and whether img/ has it."""
        self.page()
        for name in sorted(self.asked):
            print("%s\t%s" % (name, "have" if name in self.manifest else "missing"))


if __name__ == "__main__":
    if "--pictures" in sys.argv[1:]:
        with tempfile.TemporaryDirectory() as OUT:      # (nothing in public/ changes)
            Site().pictures()
    else:
        Site().build()
