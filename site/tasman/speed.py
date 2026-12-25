#!/usr/bin/env python3
"""The page /speed and the pages under it: every time that was measured, timings.csv, as graphs. Their words, and which part comes
where, are speed.md. Standard library only; build.py calls this. The graphs are SVG in the page, without a script and without a style in the markup
(their looks are at the end of style.css).

    python3 site/tasman/speed.py                what there is of each part, and what isn't measured yet
    python3 site/tasman/speed.py add FILE...    puts the rows of FILE (the same columns) into timings.csv and builds the site

A row is one measured value. Its columns:
    app, measure    the program or the part, a heading of speed.md; what was measured, in plain words
    unit, better    the unit, as it's read behind a number; whether "less" or "more" is better
    version         27, an update's number, or "before 27" for an earlier build
    value, runs, least, most    as measured, nothing rounded; of how many runs it's the middle one; empty: not known
    mac, kernel, date, where    PowerBook6,2; 7.3.9-r6; 2026-12-25; "real" or "emulated"
    series          one short word. Rows of one app and measure are drawn in one graph only if they share it, and only runs made
                    in exactly the same way on the same Mac may
    how             one plain sentence: how it was measured. The same in all of a series
An update that isn't on the list of releases (site/data/release.json) isn't out: its rows wait here and aren't on the page.
Where a figure comes from is written down elsewhere, not here.
"""
import csv
import datetime
import decimal
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
UNITS = {"s": "seconds", "ms": "milliseconds", "\u00b5s": "microseconds", "ns": "nanoseconds"}      # (behind a number they stay short)
CSV = os.path.join(HERE, "timings.csv")
COLUMNS = "app,measure,unit,better,version,value,runs,least,most,mac,kernel,date,where,series,how".split(",")
BEFORE = "before 27"
OPEN = 6                                        # (graphs of a part that are seen at once; the others are folded away)
W, LEFT, RIGHT, TOP, PLOT = 340, 40, 54, 14, 84   # a line graph's own dots: its width, room for the scale and the last value, height


def read(path):
    """The rows of a file, each checked; what's wrong ends the program, with the line."""
    with open(path, newline="", encoding="utf-8") as f:
        lines = list(csv.reader(f))
    if not lines or lines[0] != COLUMNS:
        sys.exit("speed: %s: the first line has to be %s" % (path, ",".join(COLUMNS)))
    rows = []
    for n, x in enumerate(lines[1:], 2):
        def wrong(what):
            sys.exit("speed: %s, line %d: %s" % (path, n, what))
        if len(x) != len(COLUMNS):
            wrong("%d columns, not %d" % (len(x), len(COLUMNS)))
        r = dict(zip(COLUMNS, x))
        for k in ("app", "measure", "unit", "value", "mac", "kernel", "series", "how"):
            if not r[k].strip():
                wrong("%s is empty" % k)
        if r["better"] not in ("less", "more") or r["where"] not in ("real", "emulated"):
            wrong("better is less or more, and where is real or emulated")
        if r["version"] != BEFORE and not re.fullmatch(r"\d{1,2}", r["version"]):
            wrong("the version is 27, an update's number or \"%s\", not \"%s\"" % (BEFORE, r["version"]))
        for k in ("value", "least", "most"):
            if not re.fullmatch(r"\d+(\.\d+)?" + ("" if k == "value" else "|"), r[k]):
                wrong("%s isn't a number: \"%s\"" % (k, r[k]))
        if not re.fullmatch(r"\d*", r["runs"]):
            wrong("runs isn't a number: \"%s\"" % r["runs"])
        near = lambda k: round(float(r["value"]), len(r[k].partition(".")[2]))       # (some kits give the least and the most rounded)
        if r["least"] and near("least") < float(r["least"]) or r["most"] and near("most") > float(r["most"]):
            wrong("%s isn't between %s and %s" % (r["value"], r["least"], r["most"]))
        try:
            datetime.date.fromisoformat(r["date"])
        except ValueError:
            wrong("the date isn't like 2026-12-25: \"%s\"" % r["date"])
        rows.append(r)
    return rows


def check(rows, path):
    """One series, one way of measuring: the same unit, Mac and words in all of its rows."""
    first = {}
    for r in rows:
        a = first.setdefault((r["app"], r["measure"], r["series"]), r)
        for k in ("unit", "better", "mac", "where", "how"):
            if a[k] != r[k]:
                sys.exit("speed: %s: %s, %s, series %s: %s is \"%s\" and \"%s\"" % (path, r["app"], r["measure"], r["series"], k, a[k], r[k]))


def place(v):
    return -1 if v == BEFORE else 0 if v == "27" else int(v)


def digits(texts):
    """For the tables: as many digits behind the point for all of them as the longest has; thousands with a comma."""
    n = max((len(t.partition(".")[2]) for t in texts if t), default=0)
    return lambda t: "{:,.{}f}".format(float(t), n) if t else "\u2013"


def three(texts, most=3):
    """For a graph's labels and the figures at the top: three digits, by the largest of them; never more than were measured."""
    top, n = max(float(t) for t in texts), max(len(t.partition(".")[2]) for t in texts)
    n = min(n, most, 0 if top >= 99.95 else 1 if top >= 9.995 else 2 if top >= 1 else 3)
    return lambda t: "{:,.{}f}".format(decimal.Decimal(t).quantize(decimal.Decimal(1).scaleb(-n), decimal.ROUND_HALF_UP), n)      # (35.05 is 35.1)


class Point:
    """All the rows of one version in a series, and the one that stands for them: the middle one. Of two in the middle it's the one that
    makes less of the change: the better one for the first version, the worse one for those after it."""
    def __init__(self, rows, first=False):
        s = sorted(rows, key=lambda r: float(r["value"]), reverse=(rows[0]["better"] == "more") != first)
        self.rows, self.r = rows, s[len(s) // 2]
        self.version, self.value = self.r["version"], self.r["value"]
        every = [r[k] for r in rows for k in ("value", "least", "most") if r[k]]
        self.least, self.most = (min(every, key=float), max(every, key=float)) if len(set(every)) > 1 else ("", "")
        self.runs = str(sum(int(r["runs"]) for r in rows)) if all(r["runs"] for r in rows) else ""


class Speed:
    def __init__(self, rows, words, history, inline, esc):
        """rows: timings.csv; words: speed.md; history: the release and its updates, as for Steps; inline, esc: the words' HTML."""
        self.inline, self.esc = inline, esc
        self.when = {"27" if h.get("update") is None else str(h["update"]): h["when"] for h in history}
        self.last = max(self.when, key=place)
        out = [r for r in rows if r["version"] in self.when or r["version"] == BEFORE]
        self.waiting = len(rows) - len(out)
        for r in out:                               # (nor may the words of a row that's shown tell of an update before it's out)
            for n in re.findall(r"\bupdate (\d+)", " ".join(r.values()), re.I):
                if n not in self.when:
                    sys.exit("speed: update %s isn't out, and a row that would be on the page names it: %s, %s" % (n, r["app"], r["measure"]))
        self.series = {}
        for r in out:
            self.series.setdefault((r["app"], r["measure"], r["series"]), []).append(r)
        for k, x in self.series.items():
            of = {v: [r for r in x if r["version"] == v] for v in sorted({r["version"] for r in x}, key=place)}
            self.series[k] = [Point(rows, len(of) > 1 and not i) for i, rows in enumerate(of.values())]
        self.values, self.graphs, self.runs = len(out), 0, self.apart()
        self.read(re.sub(r"<!--.*?-->", "", words, flags=re.S))
        named = {name for g in self.groups for name, _ in g["parts"]}
        lost = sorted({a for a, _, _ in self.series} - named)
        if lost:
            sys.exit("speed: speed.md has no heading \"### %s\"" % "\", \"### ".join(lost))

    def apart(self):
        """What tells apart the runs of one thing that was measured more than once: the day, or which of that day's. A graph that has
        no other graph beside it needs none: only the lone figures that are folded away under it do."""
        found, words = {}, {}
        for (app, measure, series), p in self.series.items():
            found.setdefault((app, measure, p[0].r["where"]), []).append((series, p))
        for (app, measure, _), x in found.items():
            drawn = [s for s, p in x if len(p) > 1]
            said = {}
            for s, p in x:
                d = sorted({datetime.date.fromisoformat(r["date"]) for q in p for r in q.rows})
                day = self.day(d[0], long=True) if len(d) == 1 else "%d to %s" % (d[0].day, self.day(d[-1], long=True))
                said.setdefault(("build" if p[-1].version == BEFORE else "run") + " of " + day, []).append(s)
            for text, some in said.items():
                for i, s in enumerate(some):
                    if len(x) > 1 and drawn != [s]:
                        nth = "" if len(some) == 1 else ("first", "second", "third", "fourth", "fifth")[i]
                        words[app, measure, s] = " (%s)" % (text if not nth else "%s %s" % (nth, text) if text[0] == "r" else "%s, %s run" % (text, nth))
        return words

    def read(self, text):
        self.title, self.opening, self.heads, self.always, self.groups, last = "", [], [], [], [], None
        for x in filter(None, (x.strip() for x in text.split("\n"))):
            two = [y.strip() for y in x[2:].split("|")]
            if x.startswith("# "):
                self.title, last = x[2:], self.opening
            elif x.startswith("### "):
                last = []
                self.groups[-1]["parts"].append((x[4:], last))
            elif x.startswith("## "):
                where, name = (y.strip() for y in x[3:].split("|"))
                self.groups.append({"at": where, "name": name, "text": [], "parts": [], "best": [], "say": {}})
                last = self.groups[-1]["text"]
            elif x.startswith("= "):
                self.heads.append(two)
            elif x.startswith("+ "):
                self.groups[-1]["best"].append(two)
            elif x.startswith("~ "):
                self.groups[-1]["say"][two[0]] = two[1]
            elif x.startswith("% "):
                self.always.append(x[2:])
            else:
                last.append(x)

    # ---------------------------------------------------------------- words

    def name(self, v):
        return "Before 27" if v == BEFORE else "27" if v == "27" else "Update " + v

    @staticmethod
    def day(d, year=False, long=False):
        return "%d %s" % (d.day, d.strftime("%B %Y" if year else "%B" if long else "%b"))

    def out_on(self, p):
        """A version with its day: when it came out, or for an earlier build when it was measured."""
        d = datetime.date.fromisoformat(p.r["date"]) if p.version == BEFORE else self.when[p.version]
        return "%s, %s" % (self.name(p.version), self.day(d))

    def ident(self, name):
        return re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")

    # --------------------------------------------------------------- graphs

    @staticmethod
    def top(most):
        """The number at the top of the scale: a round one, a little above the largest value."""
        p = 1.0
        while p > most:
            p /= 10
        while p * 10 <= most:
            p *= 10
        return next(p * k for k in (1, 1.2, 1.6, 2, 2.4, 3, 4, 5, 6, 8, 10, 12) if p * k >= most * 1.04)

    def hover(self, p, say, unit):
        s = "%s: %s %s" % (self.out_on(p), say(p.value), unit)
        if p.runs or p.least:
            s += " (%s)" % ", ".join(filter(None, ("%s run%s" % (p.runs, "" if p.runs == "1" else "s") if p.runs else "",
                                                     "%s to %s" % (say(p.least), say(p.most)) if p.least else "")))
        return self.esc(s)

    def line(self, points, say, exact, unit):
        """Three versions or more: a dot for each that was measured, on an axis with every version there is."""
        axis = sorted(set(self.when) | {p.version for p in points}, key=place)
        top = self.top(max(float(p.value) for p in points))
        step = (W - LEFT - RIGHT) / max(1, len(axis) - 1)
        xs = {v: LEFT + i * step for i, v in enumerate(axis)}
        at = [(xs[p.version], TOP + PLOT * (1 - float(p.value) / top)) for p in points]
        f = lambda n: ("%.1f" % n).rstrip("0").rstrip(".")
        tick = lambda n: ("%.3f" % n).rstrip("0").rstrip(".") if n < 1000 else "{:,.0f}".format(n)
        path = lambda cls, d: '<path class="%s" d="%s"/>' % (cls, d) if d else ""
        # (a G4 lays all of this out: so one path for all lines of a kind, and one for all dots)
        ys = [TOP + PLOT * (1 - k) for k in (0, .5, 1)]
        across = ["M%d %sH%s" % (LEFT, f(y), f(W - RIGHT)) for y in ys]
        out = [path("zero", across[0]), path("grid", "".join(across[1:]))]
        out += ['<text class="e" x="%d" y="%s">%s</text>' % (LEFT - 9, f(y + 4), tick(top * k)) for y, k in zip(ys, (0, .5, 1))]
        gaps, solid, dashed = [], "", ""
        for (a, p), (b, q) in zip(zip(at, points), zip(at[1:], points[1:])):
            between = axis[axis.index(p.version) + 1:axis.index(q.version)]
            piece = "M%s %sL%s %s" % tuple(f(n) for n in a + b)
            gaps += between
            solid, dashed = (solid, dashed + piece) if between else (solid + piece, dashed)
        dots = "".join("M%s %sh.01" % (f(x), f(y)) for x, y in at)
        out += [path("line", solid), path("gap", dashed), path("ring", dots), path("dot", dots)]
        out += ['<circle class="hit" cx="%s" cy="%s" r="12"><title>%s</title></circle>' % (f(x), f(y), self.hover(p, exact, unit)) for (x, y), p in zip(at, points)]
        first, last = points[0], points[-1]
        x, y = at[0]
        if x - LEFT > 50:
            out.append('<text class="v e" x="%s" y="%s">%s</text>' % (f(x - 10), f(y + 4), say(first.value)))
        else:                                       # (no room at its left: above it, or below it where the line goes up)
            out.append('<text class="v" x="%s" y="%s">%s</text>' % (f(x - 4), f(y - 10 if at[1][1] >= y - 2 and y > TOP + 8 else y + 20), say(first.value)))
        out.append('<text class="v" x="%s" y="%s">%s</text>' % (f(at[-1][0] + 10), f(at[-1][1] + 4), say(last.value)))
        base = TOP + PLOT + 17
        measured = {p.version for p in points}
        for cls, some in ("x", [v for v in axis if v in measured]), ("x no", [v for v in axis if v not in measured]):
            short, long = [v for v in some if len(v) == 1], [v for v in some if len(v) > 1]
            if short:                               # (each digit has a place of its own)
                out.append('<text class="%s" x="%s" y="%d">%s</text>' % (cls, " ".join(f(xs[v]) for v in short), base, "".join(short)))
            out += ['<text class="%s" x="%s" y="%d">%s</text>' % (cls, f(xs[v]), base, "&lt;27" if v == BEFORE else v) for v in long]
        days = []
        for v in axis:
            d = self.day(self.when[v]) if v in self.when else ""
            if d and (not days or days[-1][0] != d):
                days.append((d, xs[v]))
        out += ['<text class="no l" x="%s" y="%d">%s</text>' % (f(x - 4), base + 15, d) for d, x in days]
        said = self.esc("; ".join("%s: %s %s" % (self.name(p.version), exact(p.value), unit) for p in points))
        svg = '<svg width="%d" height="%d" viewBox="0 0 %d %d" role="img" aria-label="%s">%s</svg>' % (W, base + 20, W, base + 20, said, "".join(out))
        if gaps:                                    # (one after the other: "2 to 5")
            n = [int(v) for v in gaps]
            run = "%d to %d" % (n[0], n[-1]) if len(n) > 2 and n == list(range(n[0], n[-1] + 1)) else " and ".join(filter(None, (", ".join(gaps[:-1]), gaps[-1])))
            svg += '<p class="note">Dashed: update%s %s %s measured.</p>' % (("", run, "wasn't") if len(n) == 1 else ("s", run, "weren't"))
        return svg

    def bars(self, points, say, exact, unit):
        """Two versions: before in grey, after in blue, each with its name and its value."""
        most, out = max(float(p.value) for p in points) or 1, []
        for i, p in enumerate(points):
            w, y = 156 * float(p.value) / most, i * 24 + 3
            shape = "M120 %dh%.1fa4 4 0 0 1 4 4v7a4 4 0 0 1-4 4h-%.1fz" % (y, w - 4, w - 4) if w >= 5 else "M120 %dh%.1fv15h-%.1fz" % (y, max(w, 1), max(w, 1))
            out.append('<path class="bar%s" d="%s"><title>%s</title></path><text x="0" y="%d">%s</text><text class="v" x="%.0f" y="%d">%s</text>' % (
                "" if i else " was", shape, self.hover(p, exact, unit), y + 12, self.out_on(p), 128 + w, y + 12, say(p.value)))
        said = self.esc("; ".join("%s: %s %s" % (self.name(p.version), exact(p.value), unit) for p in points))
        return '<svg width="%d" height="46" viewBox="0 0 %d 46" role="img" aria-label="%s">%s</svg>' % (W, W, said, "".join(out))

    # --------------------------------------------------------------- tables

    def same(self, rows):
        """What's the same in all these rows, in words: the Mac, the kernel, the day."""
        def said(k, how):
            x = sorted({r[k] for r in rows})
            return how(x[0]) if len(x) == 1 else ""
        return ", ".join(filter(None, ("Emulated" if rows[0]["where"] == "emulated" else "", said("mac", str), said("kernel", "kernel {}".format),
                                       said("date", lambda d: "measured on " + self.day(datetime.date.fromisoformat(d), True)))))

    def table(self, points, say):
        """Every row of a series. A column that's empty in all of them, or the same, isn't there."""
        rows = [r for p in points for r in p.rows]
        day = lambda x: self.day(datetime.date.fromisoformat(x))
        columns = [("value", say)] + [(k, how) for k, how in (("runs", str), ("least", say), ("most", say)) if any(r[k] for r in rows)] + [
            (k, how) for k, how in (("kernel", self.esc), ("date", day)) if len({r[k] for r in rows}) > 1]
        head = "".join("<th>%s" % h.capitalize() for h in ["version"] + [k for k, _ in columns])       # (</th>, </td> and </tr> may be left out)
        body = "".join("<tr><th>%s%s" % (self.name(r["version"]), "".join("<td>%s" % (how(r[k]) if r[k] else "\u2013") for k, how in columns)) for r in rows)
        return '<table class="counts"><thead><tr>%s<tbody>%s</table>' % (head, body)

    def title_of(self, app, measure, points):
        return measure + self.runs.get((app, measure, points[0].r["series"]), "") + (" (emulated)" if points[0].r["where"] == "emulated" else "")

    def graph(self, app, measure, points, of="", table=True):
        """of: whose graph it is, said above its title where that isn't clear from the place."""
        rows = [r for p in points for r in p.rows]
        exact, say = digits([r[k] for r in rows for k in ("value", "least", "most")]), three([p.value for p in points])
        unit, better = rows[0]["unit"], rows[0]["better"]
        return '<figure class="graph"><figcaption>%s%s <span>%s, %s is better</span></figcaption>%s%s</figure>' % (
            "<span>%s</span> " % of if of else "", self.esc(self.title_of(app, measure, points)), self.esc(UNITS.get(unit, unit)), better,
            (self.bars if len(points) == 2 else self.line)(points, say, exact, unit), "" if not table else
            '<details><summary>All figures</summary><p class="note">%s %s.</p>%s</details>' % (self.esc(rows[0]["how"]), self.esc(self.same(rows)), self.table(points, exact)))

    def singles(self, app, found):
        """What was measured in one version only: a table, and under it how."""
        body, how = [], {}
        for measure, p in found:
            say = digits([p.value, p.least, p.most])
            body.append("<tr><th>%s<td>%s<td>%s %s<td>%s<td>%s" % (
                self.esc(self.title_of(app, measure, [p])), self.out_on(p), say(p.value), self.esc(p.r["unit"]), p.runs or "\u2013",
                "%s to %s" % (say(p.least), say(p.most)) if p.least else "\u2013"))
            how.setdefault((p.r["how"], self.same(p.rows)), []).append(measure)
        return ('<div class="table"><table class="numbers single"><thead><tr>%s<tbody>%s</table></div>'
                '<details><summary>How they were measured</summary>%s</details>') % (
                    "".join("<th>%s" % h for h in ("What", "Version", "Value", "Runs", "Least to most")), "".join(body),
                    "".join('<p class="note"><b>%s:</b> %s %s.</p>' % (self.esc("; ".join(dict.fromkeys(m))), self.esc(h), self.esc(s)) for (h, s), m in how.items()))

    # ----------------------------------------------------------------- page

    def found(self, app, where="real"):
        return [(m, p) for (a, m, _), p in self.series.items() if a == app and p[0].r["where"] == where]

    def part(self, app, where, of=""):
        """An app's graphs, then what was measured in one version only, then, folded away, what there's something newer or a graph of."""
        found = self.found(app, where)
        graphs = [self.graph(app, m, p, of) for m, p in found if len(p) > 1]
        self.graphs += len(graphs)
        kind = lambda m: "start" if "start" in m.lower().split(",")[0] else m
        drawn, newer = {m for m, p in found if len(p) > 1}, {kind(m) for m, p in found if p[-1].version != BEFORE}
        one = sorted(((m, p[0]) for m, p in found if len(p) == 1), key=lambda x: x[1].r["date"], reverse=True)
        fresh = {m: p for m, p in reversed(one)}         # (of each thing the newest)
        old = [(m, p) for m, p in one if m in drawn or fresh[m] is not p or p.version == BEFORE and kind(m) in newer]
        one = [(m, p[0]) for m, p in found if len(p) == 1 and not any(p[0] is q for _, q in old)]
        out = []
        if not newer:
            out.append('<p class="key">Not measured in 27 or an update yet. These are from a build before 27 came out, measured another way.</p>')
        if graphs:
            out.append('<div class="graphs">%s</div>' % "".join(graphs[:OPEN]))
        if graphs[OPEN:]:
            n = len(graphs) - OPEN
            out.append('<details class="fold"><summary>%d more graph%s</summary><div class="graphs">%s</div></details>' % (n, "" if n == 1 else "s", "".join(graphs[OPEN:])))
        if one:
            if graphs:
                out.append('<p class="key">Measured in one version so far:</p>')
            out.append(self.singles(app, one))
        if old:
            out.append('<details class="fold"><summary>Measured another way, or in earlier builds</summary>%s</details>' % self.singles(app, old))
        return out

    def best(self, app, measure):
        """The series that a figure at the top is taken from: the one that reaches the newest version, and from the oldest."""
        found = [p for m, p in self.found(app) if m == measure and len(p) > 1]
        if not found:
            sys.exit("speed: a figure or a graph that's asked for isn't in timings.csv, or in one version only: %s | %s" % (app, measure))
        return max(found, key=lambda p: (place(p[-1].version), -place(p[0].version)))

    def pick(self, app, measure, table=True):
        """One of the best graphs, for the overview or another page: with its app's name, which leads to all there is of it."""
        at = next(g["at"] for g in self.groups if any(n == app for n, _ in g["parts"]))
        return self.graph(app, measure, self.best(app, measure), '<a href="/speed/%s#%s">%s</a>' % (at, self.ident(app), self.esc(app)), table)

    def ends(self, app, measure):
        """The first and the newest value of a measure, in three digits at the most, its unit, and the two versions' names."""
        p = self.best(app, measure)
        say = three([p[0].value, p[-1].value], 1 if float(max(p[0].value, p[-1].value, key=float)) >= 2 else 3)
        return say(p[0].value), say(p[-1].value), p[0].r["unit"], self.name(p[0].version), self.name(p[-1].version)

    def figures(self):
        out = []
        for app, measure, words in self.heads:
            a, b, unit, was, now = self.ends(app, measure)
            out.append('<li><b>%s <span>\u2192</span> %s</b> %s<br>%s <small>%s to %s</small></li>' % (
                a, b, self.esc(unit), self.inline(words), was, now[0].lower() + now[1:]))
        return '<ul class="figures">%s</ul>' % "".join(out)

    def ways(self, here=""):
        """The pages, one beside the other, above each page's name."""
        x = [("/speed", self.title)] + [("/speed/" + g["at"], g["name"]) for g in self.groups if g["parts"]]
        return '<p class="among">%s</p>' % " <span>\u00b7</span> ".join(
            "<b>%s</b>" % self.inline(n) if at == here else '<a href="%s">%s</a>' % (at, self.inline(n)) for at, n in x)

    def order(self, g):
        """The parts of a page: where it says so, those with a graph first, the most versions before the others; then those without."""
        parts = [(n, about, max((len(p) for _, p in self.found(n)), default=0)) for n, about in g["parts"]]
        if "one" not in g["say"]:
            return parts, [], []
        return sorted((x for x in parts if x[2] > 1), key=lambda x: -x[2]), [x for x in parts if x[2] == 1], [x[0] for x in parts if not x[2]]

    def pages(self):
        """The address of each page, its name and its article: first those under /speed, whose graphs the overview counts."""
        out, both, special = {}, [], next((g for g in self.groups if not g["parts"]), None)
        for g in (g for g in self.groups if g["parts"]):
            before, body = self.graphs, []
            many, one, none = self.order(g)
            for i, (name, about, _) in enumerate(many + one):
                if one and i == len(many):
                    body.append('<p class="from">%s</p>' % self.inline(g["say"]["one"]))
                body.append('<h2 id="%s">%s</h2>' % (self.ident(name), self.inline(name)))
                body += ["<p>%s</p>" % self.inline(x) for x in about] + self.part(name, "real")
            if none:
                body.append('<p class="from">%s</p>' % self.inline(g["say"]["none"].replace("{apps}", ", ".join(none[:-1]) + " and " + none[-1] if none[1:] else none[0])))
            seen = [n for n, _, _ in many + one]
            emulated = [n for n in seen if self.found(n, "emulated")]
            if emulated:
                if not special:
                    sys.exit("speed: speed.md has no \"## emulated | ...\", and there are such rows")
                body.append('<h2 id="emulated">%s</h2>' % self.inline(special["name"]))
                body += ["<p>%s</p>" % self.inline(x) for x in special["text"]]
                for n in emulated:
                    body += self.part(n, "emulated", self.esc(n))
            links = ['<a href="/speed/%s#%s">%s</a>' % (g["at"], self.ident(n), self.inline(n)) for n in seen + (["Emulated"] if emulated else [])]
            at = "/speed/" + g["at"]
            out[at] = (g["name"], "\n".join([self.ways(at), "<h1>%s</h1>" % self.inline(g["name"])] + ["<p>%s</p>" % self.inline(x) for x in g["text"] + self.always]
                                            + ['<p class="contents">%s</p>' % ", ".join(links).replace('href="%s#' % at, 'href="#')] + body))
            both.append('<h2><a href="%s">%s</a></h2>\n<p class="contents">%s</p>\n<div class="graphs">%s</div>\n<p><a href="%s">All %d graphs</a></p>' % (
                at, self.inline(g["name"]), ", ".join(links), "".join(self.pick(a, m) for a, m in g["best"]), at, self.graphs - before))
        said = {"values": "{:,}".format(self.values), "graphs": self.graphs, "last": self.name(self.last).lower()}
        fill = lambda x: self.inline(re.sub(r"\{(\w+)\}", lambda m: str(said[m[1]]), x))
        return {"/speed": (self.title, "\n".join([self.ways("/speed"), "<h1>%s</h1>" % self.inline(self.title)] + ["<p>%s</p>" % fill(x) for x in self.opening[:1]]
                                                  + [self.figures()] + ["<p>%s</p>" % fill(x) for x in self.always + self.opening[1:]] + both)), **out}


def add(files):
    """New rows into timings.csv, each behind what there is of its measure, or of its part; then the site is built."""
    rows, n = read(CSV), 0
    for path in files:
        new = read(path)
        if all(r in rows for r in new):
            sys.exit("speed: %s: all of its rows are there already" % path)
        for r in new:
            same = [i for i, x in enumerate(rows) if x["app"] == r["app"] and x["measure"] == r["measure"]] or [
                i for i, x in enumerate(rows) if x["app"] == r["app"]] or [len(rows) - 1]
            rows.insert(same[-1] + 1, r)
            n += 1
    check(rows, "with the new rows")
    with open(CSV + ".new", "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(COLUMNS)
        w.writerows([r[k] for k in COLUMNS] for r in rows)
    os.replace(CSV + ".new", CSV)
    print("speed: %d rows more, %d in all" % (n, len(rows)))
    sys.exit(subprocess.run([sys.executable, os.path.join(HERE, "build.py")]).returncode)


if __name__ == "__main__":
    sys.dont_write_bytecode = True
    if sys.argv[1:2] == ["add"] and sys.argv[2:]:
        add(sys.argv[2:])
    if sys.argv[1:]:
        sys.exit(__doc__)
    from build import Site
    s = Site().speed_words()
    s.pages()
    print("%d values, %d graphs; %d values wait for their update to be out\n" % (s.values, s.graphs, s.waiting))
    print("%-24s %7s %7s  %s" % ("", "graphs", "single", "a start measured in"))
    for g in s.groups:
        for name, _ in g["parts"]:
            own = [(m, p) for (a, m, _), p in s.series.items() if a == name]
            print("%-24s %7d %7d  %s" % (name, sum(len(p) > 1 for _, p in own), sum(len(p) == 1 for _, p in own),
                                         ", ".join(sorted({q.version for m, p in own if "start" in m.lower() for q in p}, key=place)) or "-"))
