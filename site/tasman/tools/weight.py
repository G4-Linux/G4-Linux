#!/usr/bin/env python3
"""The launch page's weight, from site/tasman/public: what a browser fetches for the
first view (the page, its stylesheet and font, the mark and the hero), and for the whole
page scrolled to the end (every picture), on a 1x screen (a G4's) and a 2x one. Text is
counted gzipped, as it's sent; pictures as they are.

    python3 site/tasman/tools/weight.py [another built site's folder]
"""
import gzip
import os
import re
import sys

PUB = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "public")


def size(url, zipped=False):
    path = os.path.join(PUB, url.lstrip("/"))
    data = open(path, "rb").read()
    return len(gzip.compress(data, 9)) if zipped else len(data)


page = open(os.path.join(PUB, "index.html"), encoding="utf-8").read()
# (without the large pictures, each fetched only when it's opened: build.py enlarge(); they are counted at the end)
LARGE = r'<div class="large.*?</div></div>'
html = re.sub(LARGE, "", page)
css = re.search(r'href="(/a/style[^"]+)"', html).group(1)
font = re.search(r'href="(/a/fonts/[^"]+)"', html).group(1)
mark = re.search(r'src="(/a/art/g4[^"]+)"', html).group(1)
base = len(gzip.compress(page.encode(), 9)) + size(css, True) + size(font) + size(mark)

# Every <img>: its 1x file (src) and its 2x file (the srcset's last); a <picture>'s Dark
# source is the same weight near enough, and only one of the two is fetched.
ones, twos, first1, first2 = 0, 0, 0, 0
for m in re.finditer(r'(<picture class="([^"]*)">)?<img ([^>]+)>', html):
    if "shot-d" in (m.group(2) or ""):
        continue           # a Dark shot behind its dot: not fetched unless it's picked
    a = m.group(3)
    src = re.search(r'src="([^"]+)"', a).group(1)
    ss = re.search(r'srcset="([^"]+)"', a)
    two = ss.group(1).split(",")[-1].split()[0] if ss else src
    s1, s2 = size(src, src.endswith(".svg")), size(two, two.endswith(".svg"))
    ones += s1
    twos += s2
    if "fetchpriority" in a or "loading=" not in a:
        first1 += s1
        first2 += s2
kb = lambda n: "%d KB" % round(n / 1024)
print("first view: %s on a 1x screen, %s on a 2x screen" % (kb(base + first1), kb(base + first2)))
print("whole page: %s on a 1x screen, %s on a 2x screen (pictures load as they come into view)"
      % (kb(base + ones), kb(base + twos)))
print("page %s, stylesheet %s (gzipped), font %s" % (kb(len(gzip.compress(page.encode(), 9))), kb(size(css, True)), kb(size(font))))
large = [size(u) for x in re.findall(LARGE, page) for u in re.findall(r'<source [^>]*srcset="([^"]+)"', x)]
if large:
    print("%d pictures open larger: %s to %s, fetched only then" % (len(re.findall(LARGE, page)), kb(min(large)), kb(max(large))))
