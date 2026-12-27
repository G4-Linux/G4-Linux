#!/usr/bin/env python3
"""The technical page's words, technical.md, as HTML for build.py. Standard library only.

It knows the part of Markdown those words use, and does five things more:
- every section and item has an id of its own, made from its heading, and a link to it;
- the files and patches the words name are links into the repository. Its address is content.json's "project", the one
  place that has it, and the words can say {project} too. A name is linked only if the repository has that file;
- a line that starts with **What it bought:**, **Checked with:** or **Where:** goes in the panel at the item's end;
- a block that starts with ```layers is the drawing of the system's layers: a line each, "Layer | elsewhere | ours, changed or same |
  here". {n:FOLDER} in it is the number of patches in that folder of the repository (or folders, with a space between), counted as the page is made;
- a table of numbers gets a bar under each one, drawn as SVG (a width in the markup would be a style, which the site's
  own rules refuse). Nothing is worked out for the reader: the bars only show the numbers that are there.
Nothing is folded away: what isn't measured, or waits for somebody to try it, is as easy to see as what a change bought.

    python3 site/tasman/technical.py             every link it makes to the repository, and what it couldn't find
    python3 site/tasman/technical.py --online    ...and whether the project's page on GitHub has each one yet (one request)
"""
import glob
import html
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PATCHES = "forge/portage/patches"
WEBKIT = PATCHES + "/net-libs/webkit-gtk"
# Whose patches a bare number is: by the word before it, or by the section or item it's in.
OWNERS = {"kernel": "kernel/patches/linux", "Mesa": PATCHES + "/media-libs/mesa", "WebKit": WEBKIT, "GTK": PATCHES + "/x11-libs/gtk+:3",
          "BlueZ": PATCHES + "/net-wireless/bluez", "Remmina": PATCHES + "/net-misc/remmina",
          "xf86-video-nouveau": PATCHES + "/x11-drivers/xf86-video-nouveau"}
SECTIONS = {"The kernel": "kernel/patches/linux", "The browser engine": WEBKIT,
            "Waiting for somebody with that computer": "kernel/patches/to-test",
            "The new codecs, by PowerPC Ports": PATCHES + "/media-video/ffmpeg"}
FACTS = re.compile(r"\*\*(What it [^*]+|Checked with|Where):\*\*\s*(.*)")
STATES = re.compile(r"In Tasman(?:'s kernel)?(?:, off)?|First update|On trial|Draft|Not in the system")
# (a file whose name has a word the site never uses is linked by its folder)
UNSAID = re.compile(r"(?i)apple|catalina|macos|leopard|finder|safari|itunes")
NUMBER = re.compile(r"\s*(?:about |nearly )?(\d[\d,]*\.?\d*)(?: to (\d[\d,]*\.?\d*))?")


def repository():
    d = HERE
    while not os.path.exists(os.path.join(d, ".git")) and d != os.path.dirname(d):
        d = os.path.dirname(d)
    return d


class Technical:
    def __init__(self, text, project, leads=None, repo=None):
        self.project, self.leads, self.repo = project, leads or {}, repo or repository()
        self.links, self.lost, self.ids = [], [], {}
        self.base = None                                  # (the folder that a bare patch number is in, here)
        self.blocks = self.read(text.replace("{project}", project))

    # --------------------------------------------------------------- the words

    def read(self, text):
        """[kind, ...] for each heading, paragraph, list, table, code block and mark."""
        out, lines, i = [], text.split("\n"), 0
        while i < len(lines):
            x = lines[i]
            if not x.strip():
                i += 1
            elif x.startswith("<!--"):
                j = i
                while "-->" not in lines[j]:
                    j += 1
                i = j + 1
            elif x.startswith("```"):
                j = next(k for k in range(i + 1, len(lines)) if lines[k].startswith("```"))
                out.append(("layers" if x[3:].strip() == "layers" else "code", "\n".join(lines[i + 1:j])))
                i = j + 1
            elif re.match(r"#{1,3} ", x):
                level, words = x.split(" ", 1)
                out.append(("h%d" % len(level), words.strip()))
                i += 1
            elif x.startswith("|"):
                j = i
                while j < len(lines) and lines[j].startswith("|"):
                    j += 1
                rows = [[c.strip().replace("\\|", "|") for c in re.split(r"(?<!\\)\|", r.strip()[1:-1])] for r in lines[i:j]]
                out.append(("table", rows[0], rows[2:]))
                i = j
            elif re.match(r"(- |\d+\. )", x):
                kind, items = "ul" if x[0] == "-" else "ol", []
                while i < len(lines) and re.match(r"(- |\d+\. |  +\S)", lines[i]):
                    if lines[i].startswith(" "):
                        items[-1] += " " + lines[i].strip()
                    else:
                        items.append(lines[i].split(" ", 1)[1].strip())
                    i += 1
                out.append((kind, items))
            else:
                j = i
                while j < len(lines) and lines[j].strip() and not re.match(r"(\||```|#{1,3} |<!--|- )", lines[j]):
                    j += 1
                j = max(j, i + 1)
                facts, para = [], []
                for y in lines[i:j]:
                    m = FACTS.match(y)
                    if m:
                        facts.append([m.group(1), m.group(2)])
                    elif facts:
                        facts[-1][1] += " " + y.strip()
                    else:
                        para.append(y.strip())
                if para:
                    out.append(("p", " ".join(para)))
                if facts:
                    out.append(("facts", facts))
                i = j
        return out

    @staticmethod
    def plain(words):
        return re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", re.sub(r"[`*]", "", words))

    def slug(self, words):
        s = re.sub(r"[^a-z0-9]+", "-", self.plain(words).lower().replace("'", "").replace("\u2019", "")).strip("-")
        if len(s) > 44:
            s = s[:45].rsplit("-", 1)[0]
        if s in self.ids.values():
            raise SystemExit("technical.md: two headings would have the address #%s" % s)
        self.ids[words] = s
        return s

    # ---------------------------------------------------- links to the repository

    def find(self, name, base=None):
        """The repository's own path for a name as the words give it: whole, or as far as it's clear which one is meant
        (kernel/patches/linux/0002), or without the folder (base) or the patches' common one. None if it hasn't one."""
        if not name or name.startswith("/") or re.search(r"[\s=*<>$]", name):
            return None
        number = re.fullmatch(r"0\d{3}[a-z]?", name)
        if "/" not in name and not number and not name.endswith(".patch"):
            return None
        for folder in ([base] if number else ["", PATCHES] + ([base] if base else [])):
            if folder is None:
                continue
            at = os.path.join(self.repo, folder, name.rstrip("/"))
            if os.path.exists(at) and not number:
                return os.path.relpath(at, self.repo)
            if re.search(r"(^|/)0\d{3}[a-z]?$", name):
                got = [g for g in glob.glob(glob.escape(at) + "*") if not re.match(r"[0-9a-z]", g[len(at):])]
                if len(got) == 1:
                    return os.path.relpath(got[0], self.repo)
        if re.fullmatch(r"[\w+-]+/0\d{3}[a-z]?", name):         # (gst-plugins-base/0001: a package without its category)
            got = glob.glob(os.path.join(self.repo, PATCHES, "*", name + "-*"))
            if len(got) == 1:
                return os.path.relpath(got[0], self.repo)
        if name.endswith(".patch") and "/" not in name:
            got = glob.glob(os.path.join(self.repo, PATCHES, "*", "*", name))
            if len(got) == 1:
                return os.path.relpath(got[0], self.repo)
        return None

    def link(self, words, path):
        if UNSAID.search(path):
            path = os.path.dirname(path)
        self.links.append((re.sub(r"<[^>]+>", "", words), path))
        kind = "tree" if os.path.isdir(os.path.join(self.repo, path)) else "blob"
        return '<a href="%s/%s/main/%s">%s</a>' % (self.project, kind, html.escape(path.replace("+", "%2B").replace(":", "%3A")), words)

    def inline(self, words, numbers=False):
        """`code`, **bold**, *italic* and [text](address), and links to the files and patches named. numbers: a bare patch
        number is one too, where it's clear whose it is."""
        kept, base = [], [None]

        def keep(x):
            kept.append(x)
            return "\0%d\0" % (len(kept) - 1)

        def code(m):
            name = m.group(1)
            # (a command is cut between its words, not at a hyphen)
            shown = "<code>%s</code>" % " ".join('<span class="nc">%s</span>' % html.escape(w) if "-" in w and "/" not in w and len(w) < 48
                                                 else html.escape(w) for w in name.split(" "))
            path = self.find(name, base[0] or self.base)
            if path:
                if "/" in name:
                    base[0] = os.path.dirname(path) if not os.path.isdir(os.path.join(self.repo, path)) else path
                return keep(self.link(shown, path))
            if "/" in name and name.split("/")[0] in ("kernel", "forge", "scripts", "shell", "apps", "branding", "docs", "installer", "browser", "overlay"):
                self.lost.append(name)
            return keep(shown)

        # (whose a number is, said by the word before it: "Mesa 0004", "BlueZ (`0003`)", "WebKit 0036 to 0039")
        def owned(m):
            who, between, first, rest, last = m.groups()
            a, b = self.find(first, OWNERS[who]), self.find(last, OWNERS[who]) if last else None
            one = keep(self.link(first, a)) if a else first
            return who + between + one + (rest + (keep(self.link(last, b)) if b else last) if last else "")
        words = re.sub(r"\b(%s)(`? \(?`?)(0\d{3}[a-z]?)(?:(`? (?:to|and) `?)(0\d{3}[a-z]?))?(?=\b)" % "|".join(OWNERS), owned, words) if numbers else words
        t = re.sub(r"`([^`]+)`", code, words)
        t = re.sub(r"\[([^\]]+)\]\(([^)\s]+)\)", lambda m: keep('<a href="%s">%s</a>' % (html.escape(m.group(2), quote=True), html.escape(m.group(1)))), t)
        t = html.escape(t, quote=True)
        t = re.sub(r"(?<![\w-])([A-Za-z]{2,}-\d[\w.]*(?:-\w+)*|\d+-(?:inch|bit))(?![\w-])", r'<span class="nb">\1</span>', t)
        if numbers and self.base:
            def bare(m):
                path = self.find(m.group(1), self.base)
                return keep(self.link(m.group(1), path)) if path else m.group(1)
            t = re.sub(r"(?<![\w.\0])(0\d{3}[a-z]?)(?!\w|\.\d)", bare, t)
        t = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", t)
        t = re.sub(r"\*(.+?)\*", r"<em>\1</em>", t)
        t = re.sub(r"(?<=\d)\^(\d+)", r"<sup>\1</sup>", t)
        while "\0" in t:
            t = re.sub("\0(\\d+)\0", lambda m: kept[int(m.group(1))], t)
        return t.replace("`", "")

    # --------------------------------------------------------------- the pieces

    @staticmethod
    def state(words):
        """Where a piece is, as a small label: In Tasman, or what it's still waiting for."""
        return '<span class="state%s">%s</span>' % ("" if words in ("In Tasman", "In Tasman's kernel") else " wait", html.escape(words))

    def facts(self, items):
        rows = []
        for k, v in items:
            if k == "Where":
                parts = [p.strip() for p in v.split(" \u00b7 ")]
                m = STATES.match(parts[-1])
                shown = ['<span class="nb">%s</span>' % html.escape(p) if re.fullmatch(r"[\w ]+ \d[\w.]*", p) else self.inline(p, numbers=True) for p in parts]
                if m:
                    rest = parts[-1][m.end():].lstrip("; ")
                    shown[-1:] = [self.state(m.group(0))] + ([self.inline(rest, numbers=True)] if rest else [])
                v = ' <span class="sep">\u00b7</span> '.join(shown)
            else:
                v = self.inline(v[:1].upper() + v[1:], numbers=True)
            rows.append('<div class="%s"><dt>%s</dt><dd>%s</dd></div>' % (
                "bought" if k.startswith("What it") else "where" if k == "Where" else "checked", html.escape(k), v))
        return '<dl class="facts">%s</dl>' % "".join(rows)

    def table(self, head, rows):
        score = [h.split(",")[0] for h in head] == ["What", "Before", "After", "Where"]

        def value(cell):
            m = NUMBER.match(self.plain(cell))
            return float((m.group(2) or m.group(1)).replace(",", "")) if m else None
        cells = [[value(c) for c in r] for r in rows]
        numeric = [all(r[k] is not None for r in cells) for k in range(len(head))]
        numeric[0] = False
        if any(h in ("Patch", "Where", "How many") for h in head):         # (a count of things isn't a measurement)
            numeric = [False] * len(head)
        if score:
            numeric = [False, True, True, False]
            for r, row in zip(cells, rows):              # ("FFmpeg in C", then "1.74 times as fast": one, and 1.74 of it)
                if r[1] is None and "times as fast" in row[2]:
                    r[1] = 1.0
        them = [k for k, n in enumerate(numeric) if n]
        kind = "score" if score else "numbers" if them and sum(numeric) == len(head) - 1 else "words"
        # One scale for the whole table where its numbers are of one kind and not too far apart; else each row has its own.
        units = {re.sub(r"^\s*(about |nearly )?[\d.,]+( to [\d.,]+)?\s*", "", self.plain(row[k])) for row in rows for k in them}
        every = [r[k] for r in cells for k in them if r[k]]
        one = bool(every) and len(units) == 1 and max(every) / min(every) < 40 and not score

        def shade(k):
            h = self.plain(head[k])
            return "was" if re.match(r"Before|GTK's own|C,|C_LOOP|C$", h) else "mid" if h.startswith("First") else "now"
        out = []
        for row, r in zip(rows, cells):
            top = max(every) if one else max((r[k] for k in them if r[k]), default=1)
            tds = []
            for k, c in enumerate(row):
                x = self.inline(c, numbers=self.plain(head[k]) in ("Patch", "Where") or k == 0)
                lead = self.leads.get(self.plain(row[0])) if score and k == 3 else None
                if lead:
                    x = '<a href="#%s">%s</a>' % (self.ids[lead], re.sub(r"</?a[^>]*>", "", x))
                label = "" if k == 0 else ' data-h="%s"' % html.escape(self.plain(head[k]), quote=True)
                if k in them and kind != "words":
                    bar = "" if r[k] is None else ('<svg class="bar %s" width="%s%%" height="7" aria-hidden="true"><rect width="100%%" height="7"/></svg>'
                                                   % (shade(k), ("%.1f" % (100 * r[k] / top)).rstrip("0").rstrip(".")))
                    x = "<span>%s</span>%s" % (x, bar)
                tds.append('<th scope="row">%s</th>' % x if k == 0 else "<td%s>%s</td>" % (label, x))
            out.append("<tr>%s</tr>" % "".join(tds))
        note = '<p class="key">Each row\'s bars have a scale of their own.</p>' if kind == "numbers" and not one else ""
        return '<div class="table"><table class="%s c%d"><thead><tr>%s</tr></thead><tbody>%s</tbody></table></div>%s' % (
            kind, len(head), "".join('<th scope="col">%s</th>' % self.inline(h) for h in head), "".join(out), note)

    def layers(self, words):
        def count(m):
            n = sum(len(glob.glob(os.path.join(self.repo, d, "*.patch"))) for d in m.group(1).split(" "))
            if not n:
                raise SystemExit("technical.md: no patches in %s" % m.group(1))
            return str(n)
        who = {"ours": "Ours", "changed": "Changed by us", "same": "As it comes"}
        rows = []
        for line in words.split("\n"):
            name, other, kind, here = [x.strip() for x in line.split("|")]
            rows.append('<tr><th scope="row">%s</th><td>%s</td><td class="%s"><b>%s</b>%s</td></tr>' % (
                self.inline(name), self.inline(other), kind, who[kind], self.inline(re.sub(r"\{n:([^}]+)\}", count, here))))
        return ('<div class="stack"><table><thead><tr><th scope="col"><span class="vh">Layer</span></th><th scope="col">Many light Linux desktops</th>'
                '<th scope="col">G4 Linux</th></tr></thead><tbody>%s</tbody></table></div>' % "\n".join(rows))

    def block(self, b, numbers=True):
        kind = b[0]
        if kind == "layers":
            return self.layers(b[1])
        if kind == "p":
            return "<p>%s</p>" % self.inline(b[1], numbers=numbers)
        if kind in ("ul", "ol"):
            return "<%s>%s</%s>" % (kind, "".join("<li>%s</li>" % self.inline(x, numbers=True) for x in b[1]), kind)
        if kind == "code":
            return "<pre><code>%s</code></pre>" % html.escape(b[1])
        if kind == "table":
            return self.table(b[1], b[2])
        return self.facts(b[1])

    def html(self):
        """(the contents, [id, name, [(id, name)]] a section; the title; the opening words; the sections)."""
        title, opening, sections = "", [], []
        for b in self.blocks:
            if b[0] == "h1":
                title = b[1]
            elif b[0] == "h2":
                sections.append([b[1], [], []])
            elif b[0] == "h3":
                sections[-1][2].append([b[1], []])
            elif not sections:
                opening.append(b)
            else:
                (sections[-1][2][-1][1] if sections[-1][2] else sections[-1][1]).append(b)
        for name, _, items in sections:                   # (the ids first: the first table links to items further down)
            self.slug(name)
            for x in items:
                self.slug(x[0])
        missing = [v for v in self.leads.values() if v not in self.ids]
        if missing:
            raise SystemExit("technical.md: no heading \"%s\" (content.json, technical: leads)" % missing[0])
        first = "\n".join(self.block(b, numbers=False) for b in opening)
        # (where a piece can be, in the opening's own words, wears the label it has at each item)
        first = re.sub(r"<em>(In Tasman|First update|On trial|Draft)</em>", lambda m: self.state(m.group(1)), first)
        contents, body = [], []
        for name, intro, items in sections:
            k, self.base = self.ids[name], SECTIONS.get(name)
            contents.append((k, self.inline(name), [(self.ids[x[0]], self.inline(x[0])) for x in items]))
            body.append('<section id="%s" aria-labelledby="t-%s">\n<h2 id="t-%s">%s%s</h2>' % (k, k, k, self.inline(name), self.hash(k, name)))
            body += [self.block(b) for b in intro]
            for words, blocks in items:
                k, self.base = self.ids[words], SECTIONS.get(words, SECTIONS.get(name))
                body.append('<div class="piece" id="%s">\n<h3>%s%s</h3>' % (k, self.inline(words), self.hash(k, words)))
                body += [self.block(b) for b in blocks] + ["</div>"]
            body.append("</section>")
        return contents, self.inline(title), first, "\n".join(body)

    def hash(self, k, words):
        return '<a class="hash" href="#%s" aria-label="Link to: %s">#</a>' % (k, html.escape(self.plain(words), quote=True))


if __name__ == "__main__":
    import json
    import urllib.request
    c = json.load(open(os.path.join(HERE, "content.json"), encoding="utf-8"))
    t = Technical(open(os.path.join(HERE, "technical.md"), encoding="utf-8").read(), c["project"], c["technical"].get("leads"))
    t.html()
    for words, path in t.links:
        print("%-52s %s" % (words, path))
    tracked = subprocess.run(["git", "-C", t.repo, "ls-files"], capture_output=True, text=True, check=True).stdout.split("\n")
    known = set(tracked) | {f[:i] for f in tracked for i in range(len(f)) if f[i] == "/"}
    new = sorted({path for _, path in t.links} - known)
    for path in new:
        print("NOT COMMITTED: %s" % path, file=sys.stderr)
    if "--online" in sys.argv[1:]:
        tree = json.load(urllib.request.urlopen(t.project.replace("https://github.com/", "https://api.github.com/repos/")
                                                + "/git/trees/main?recursive=1", timeout=30))
        there = {x["path"] for x in tree["tree"]}
        out = sorted({path for _, path in t.links} - there)
        print("".join("NOT ONLINE YET: %s\n" % x for x in out) + "online: %d of %d%s" % (
            len({path for _, path in t.links} & there), len({path for _, path in t.links}),
            " (GitHub's list was cut short)" if tree.get("truncated") else ""), file=sys.stderr)
        new += out
    for name in t.lost:
        print("not in the repository, so not a link: %s" % name, file=sys.stderr)
    sys.exit(1 if new else 0)
