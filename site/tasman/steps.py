#!/usr/bin/env python3
"""The words of /steps, steps.md, as HTML for build.py. Standard library only. (steps.md says how its lines are written.)

Each line keeps its own word, Faster, New, Fixed or Safer: a colour alone wouldn't say it. Every number of steps on the
page is counted here, from the lines. An update's date and the address of its notes come from the list of releases, as on
/releases; one that isn't on that list isn't out, and stops the build. The release itself stands under its updates, in parts.

    python3 site/tasman/steps.py        the count by update, part and kind, and the lines that are too long
"""
import re
import sys

KINDS = ("Faster", "New", "Fixed", "Safer")
WORDS = 27                                      # (about 25 are aimed at; a longer line is named)


class Steps:
    def __init__(self, text, history, inline):
        """history: the release and its updates, as in site/data/release.json, each with "when", its day. inline: the words' HTML."""
        self.history, self.inline = {h.get("update"): h for h in history}, inline
        self.title, self.opening, self.updates = "", [], []         # (updates: [number, [(kind, words)], [paragraph]])
        self.name, self.about, self.parts = "", [], []              # (the release: its name, what's said first, parts: like updates)
        self.read(re.sub(r"<!--.*?-->", "", text, flags=re.S))

    def read(self, text):
        seen, last = set(), None                                    # (last: the update or the part that a line belongs to)
        for x in filter(None, (x.strip() for x in text.split("\n"))):
            if x.startswith("# "):
                self.title = x[2:]
            elif x.startswith("### "):
                if not self.name or x[4:] in [name for name, _, _ in self.parts]:
                    sys.exit("steps.md: \"%s\" is there twice, or isn't under the release" % x)
                last = (x[4:], [], [])
                self.parts.append(last)
            elif x.startswith("## "):
                m = re.fullmatch(r"## Update (\d+)", x)
                if self.name:
                    sys.exit("steps.md: the release is the last section: \"%s\" is under it" % x)
                if m and int(m.group(1)) in self.history:
                    last = (int(m.group(1)), [], [])
                    self.updates.append(last)
                elif self.history[None]["name"].startswith(x[3:]):
                    self.name, last = x[3:], None
                else:
                    sys.exit("steps.md: \"%s\" isn't on the list of releases (site/data/release.json)" % x)
            elif x.startswith("- "):
                kind, _, words = x[2:].partition(": ")
                if kind not in KINDS or not words or words in seen or not last:
                    sys.exit("steps.md: %s: %s" % ("twice" if words in seen else "not one of %s, or in no part" % ", ".join(KINDS), x))
                seen.add(words)
                last[1].append((kind, words))
            else:
                (last[2] if last else self.about if self.name else self.opening).append(x)
        numbers = [n for n, _, _ in self.updates]
        if numbers != sorted(set(numbers), reverse=True):
            sys.exit("steps.md: the updates aren't newest first, or one is there twice")

    @staticmethod
    def day(h):
        if h.get("version") == "2027" and h.get("update") is None:
            return "24 December 2026"       # (GitHub's entry for it is the 27.1 disc's now, of the 28th)
        return "%d %s" % (h["when"].day, h["when"].strftime("%B %Y"))

    @staticmethod
    def count(lines):
        return [sum(k == kind for k, _ in lines) for kind in KINDS]

    def missing(self):
        """The updates that are out and have no lines yet."""
        return sorted(set(self.history) - {None} - {n for n, _, _ in self.updates})

    @staticmethod
    def said(lines):
        """How many, in words: "12 steps: 5 faster, 7 new"."""
        kinds = ", ".join("%d %s" % (c, k.lower()) for c, k in zip(Steps.count(lines), KINDS) if c)
        return "%d step%s: %s" % (len(lines), "" if len(lines) == 1 else "s", kinds)

    def list(self, lines, after):
        return ['<ul class="steps">\n%s\n</ul>' % "\n".join(
            '<li><b class="%s">%s</b> %s</li>' % (k.lower(), k, self.inline(words)) for k, words in lines)] + [
            "<p>%s</p>" % self.inline(x) for x in after]

    def html(self):
        """The article: its opening, the table of updates, each one's lines, and the release's, part by part."""
        every, whole = ([x for _, lines, _ in group for x in lines] for group in (self.updates, self.parts))
        release = self.history[None]
        said = {"steps": len(every), "updates": len(self.updates), "release": len(whole), "since": self.day(release)}
        out = ["<h1>%s</h1>" % self.inline(self.title)] + ["<p>%s</p>" % self.inline(x.format(**said)) for x in self.opening]

        def row(first, day, lines, tag="td"):
            return "<tr>%s<td>%s</td>%s</tr>" % (first, day, "".join("<td>%s</td>" % (n or "\u2013") for n in [len(lines)] + self.count(lines)))
        rows = [row('<th scope="row"><a href="#update-%d">Update %d</a></th>' % (n, n), self.day(self.history[n]), lines) for n, lines, _ in self.updates]
        if self.parts:
            rows.append(row('<th scope="row"><a href="#release">%s</a></th>' % self.name, self.day(release), whole))
        out.append('<div class="table"><table class="counts"><thead><tr>%s</tr></thead><tbody>%s</tbody><tfoot>%s</tfoot></table></div>' % (
            "".join('<th scope="col">%s</th>' % x for x in ("", "Out on", "Steps") + KINDS), "".join(rows),
            row('<th scope="row">All</th>', "", every + whole)))

        def head(ident, name, h, lines):
            return ['<section id="%s" aria-labelledby="t-%s">\n<h2 id="t-%s">%s</h2>' % (ident, ident, ident, name),
                    '<p class="key"><time datetime="%s">%s</time> \u00b7 %s \u00b7 <a href="%s">Release notes</a></p>' % (
                        h["when"].date(), self.day(h), self.said(lines), h["url"])]
        for n, lines, after in self.updates:
            out += head("update-%d" % n, "Update %d" % n, self.history[n], lines) + self.list(lines, after) + ["</section>"]
        if self.parts:
            parts = [(re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-"), self.inline(name), lines, after) for name, lines, after in self.parts]
            out += head("release", self.name, release, whole) + ["<p>%s</p>" % self.inline(x.format(**said)) for x in self.about]
            out.append('<ul class="parts">%s</ul>' % "".join('<li><a href="#%s">%s</a> %d</li>' % (i, name, len(lines)) for i, name, lines, _ in parts))
            for i, name, lines, after in parts:
                out += ['<h3 id="%s">%s</h3>' % (i, name), '<p class="key">%s</p>' % self.said(lines)] + self.list(lines, after)
            out.append("</section>")
        return "\n".join(out)


if __name__ == "__main__":
    sys.dont_write_bytecode = True
    from build import Site
    s = Site().steps_words()
    groups = [("update %d" % n, lines) for n, lines, _ in s.updates], [(name, lines) for name, lines, _ in s.parts]
    print("%-36s %5s  %s" % ("", "steps", "  ".join("%6s" % k for k in KINDS)))
    for group, total in zip(groups, ("all updates", s.name)):
        for name, lines in group + [(total, [x for _, lines in group for x in lines])] if group else []:
            print("%-36s %5d  %s" % (name, len(lines), "  ".join("%6d" % n for n in s.count(lines))))
    for name, lines in groups[0] + groups[1]:
        for _, words in lines:
            w = len(re.sub(r"\*Seen in an emulated Mac\.\*", "", words).split())
            if w > WORDS:
                print("%s: %d words: %s" % (name, w, words))
    for n in s.missing():
        print("update %d has no lines yet" % n)
