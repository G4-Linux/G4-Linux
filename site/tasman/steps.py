#!/usr/bin/env python3
"""The words of /steps, steps.md, as HTML for build.py. Standard library only. (steps.md says how its lines are written.)

Each line keeps its own word, Faster, New, Fixed or Safer: a colour alone wouldn't say it. Every number of steps on the
page is counted here, from the lines. An update's date and the address of its notes come from the list of releases, as on
/releases; one that isn't on that list isn't out, and stops the build.

    python3 site/tasman/steps.py        the count by update and kind, and the lines that are too long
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
        self.read(re.sub(r"<!--.*?-->", "", text, flags=re.S))

    def read(self, text):
        seen = set()
        for x in filter(None, (x.strip() for x in text.split("\n"))):
            if x.startswith("# "):
                self.title = x[2:]
            elif x.startswith("## "):
                m = re.fullmatch(r"## Update (\d+)", x)
                if not m or int(m.group(1)) not in self.history:
                    sys.exit("steps.md: \"%s\" isn't an update on the list of releases (site/data/release.json)" % x)
                self.updates.append((int(m.group(1)), [], []))
            elif x.startswith("- "):
                kind, _, words = x[2:].partition(": ")
                if kind not in KINDS or not words or words in seen:
                    sys.exit("steps.md: %s: %s" % ("twice" if words in seen else "not one of %s" % ", ".join(KINDS), x))
                seen.add(words)
                self.updates[-1][1].append((kind, words))
            else:
                (self.updates[-1][2] if self.updates else self.opening).append(x)
        numbers = [n for n, _, _ in self.updates]
        if numbers != sorted(set(numbers), reverse=True):
            sys.exit("steps.md: the updates aren't newest first, or one is there twice")

    @staticmethod
    def day(h):
        return "%d %s" % (h["when"].day, h["when"].strftime("%B %Y"))

    @staticmethod
    def count(lines):
        return [sum(k == kind for k, _ in lines) for kind in KINDS]

    def missing(self):
        """The updates that are out and have no lines yet."""
        return sorted(set(self.history) - {None} - {n for n, _, _ in self.updates})

    def html(self):
        """The article: its opening, the table of updates, and each one's lines."""
        every = [x for _, lines, _ in self.updates for x in lines]
        said = {"steps": len(every), "updates": len(self.updates), "since": self.day(self.history[None])}
        out = ["<h1>%s</h1>" % self.inline(self.title)] + ["<p>%s</p>" % self.inline(x.format(**said)) for x in self.opening]

        def row(first, day, lines, tag="td"):
            return "<tr>%s<td>%s</td>%s</tr>" % (first, day, "".join("<td>%s</td>" % (n or "\u2013") for n in [len(lines)] + self.count(lines)))
        out.append('<div class="table"><table class="counts"><thead><tr>%s</tr></thead><tbody>%s</tbody><tfoot>%s</tfoot></table></div>' % (
            "".join('<th scope="col">%s</th>' % x for x in ("Update", "Out on", "Steps") + KINDS),
            "".join(row('<th scope="row"><a href="#update-%d">Update %d</a></th>' % (n, n), self.day(self.history[n]), lines) for n, lines, _ in self.updates),
            row('<th scope="row">All</th>', "", every)))
        for n, lines, after in self.updates:
            h = self.history[n]
            kinds = ", ".join("%d %s" % (c, k.lower()) for c, k in zip(self.count(lines), KINDS) if c)
            out.append('<section aria-labelledby="update-%d">\n<h2 id="update-%d">Update %d</h2>' % (n, n, n))
            out.append('<p class="key"><time datetime="%s">%s</time> \u00b7 %d step%s: %s \u00b7 <a href="%s">Release notes</a></p>' % (
                h["when"].date(), self.day(h), len(lines), "" if len(lines) == 1 else "s", kinds, h["url"]))
            out.append('<ul class="steps">\n%s\n</ul>' % "\n".join(
                '<li><b class="%s">%s</b> %s</li>' % (k.lower(), k, self.inline(words)) for k, words in lines))
            out += ["<p>%s</p>" % self.inline(x) for x in after] + ["</section>"]
        return "\n".join(out)


if __name__ == "__main__":
    sys.dont_write_bytecode = True
    from build import Site
    s = Site().steps_words()
    print("%-10s %5s  %s" % ("", "steps", "  ".join("%6s" % k for k in KINDS)))
    for name, lines in [("update %d" % n, lines) for n, lines, _ in s.updates] + [("all", [x for _, lines, _ in s.updates for x in lines])]:
        print("%-10s %5d  %s" % (name, len(lines), "  ".join("%6d" % n for n in s.count(lines))))
    for n, lines, _ in s.updates:
        for _, words in lines:
            w = len(re.sub(r"\*Seen in an emulated Mac\.\*", "", words).split())
            if w > WORDS:
                print("update %d: %d words: %s" % (n, w, words))
    for n in s.missing():
        print("update %d has no lines yet" % n)
