#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The addresses that browser/lightway.h knows: which page of a site is which one in its light edition, and which addresses look like an article's. The Browser's own code answers, without a window.

  browser-light-sites.py            the rules; no network
  browser-light-sites.py --online   and whether the light editions are still there: each light address below is asked for once, as the Browser would. Before an update, and when somebody says that one is gone
"""
import os, re, shlex, subprocess, sys, tempfile, urllib.request
ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../.."))
SPY = """#define main browser_main
#include "g4-browser.c"
#undef main
int main(void)
{
	char line[4096];
	while (fgets(line, sizeof line, stdin)) {
		g_strchomp(line);
		g_autofree char *light = other_edition(line, TRUE), *full = other_edition(line, FALSE);
		printf("%s\\t%s\\t%d\\n", light ? light : "-", full ? full : "-", like_an_article(line));
	}
	return 0;
}
"""
EDITIONS = """
https://www.cnn.com/                                                       https://lite.cnn.com/                                      https://www.cnn.com/
https://edition.cnn.com/?refresh=1                                         https://lite.cnn.com/                                      https://www.cnn.com/
https://edition.cnn.com/2026/12/22/entertainment/clint-eastwood-death      https://lite.cnn.com/2026/12/22/entertainment/clint-eastwood-death   https://www.cnn.com/2026/12/22/entertainment/clint-eastwood-death
https://www.npr.org                                                        https://text.npr.org/                                      https://www.npr.org/
https://www.npr.org/2026/11/13/nx-s1-6039203/kratom-7-oh-dea-addiction     https://text.npr.org/nx-s1-6039203                         https://www.npr.org/nx-s1-6039203
https://www.npr.org/sections/health/2026/12/28/g-s1-156764/profiles?x=1    https://text.npr.org/g-s1-156764                           https://www.npr.org/g-s1-156764
https://www.csmonitor.com/                                                 https://www.csmonitor.com/layout/set/text/textedition      https://www.csmonitor.com/
https://www.csmonitor.com/Business/2026/1203/encryption-ai-nsa-math-security  https://www.csmonitor.com/text_edition/Business/2026/1203/encryption-ai-nsa-math-security  https://www.csmonitor.com/Business/2026/1203/encryption-ai-nsa-math-security
https://www.cbc.ca/                                                        https://www.cbc.ca/lite/news                               https://www.cbc.ca/news
https://www.cbc.ca/news/business/cuba-strike-sherritt-stock-9.7476306      https://www.cbc.ca/lite/story/9.7476306                    https://www.cbc.ca/9.7476306
https://www.bbc.com/mundo                                                  https://www.bbc.com/mundo.lite                             https://www.bbc.com/mundo
https://www.bbc.com/mundo/articles/cwlyyr1grdg5o                           https://www.bbc.com/mundo/articles/cwlyyr1grdg5o.lite      https://www.bbc.com/mundo/articles/cwlyyr1grdg5o
https://duckduckgo.com/                                                    https://lite.duckduckgo.com/lite/                          https://duckduckgo.com/
https://duckduckgo.com/?t=h_&q=powerbook+g4&ia=web                         https://lite.duckduckgo.com/lite/?q=powerbook+g4           https://duckduckgo.com/?q=powerbook+g4
"""
MORE = [f"https://www.bbc.com/{s}.lite" for s in "afrique arabic gahuza hindi indonesia persian pidgin portuguese russian swahili turkce ukrainian urdu vietnamese".split()]
NONE = """https://www.cnn.com/world https://www.cnn.com/videos/world/2026/12/22/x.cnn https://money.cnn.com/ https://www.npr.org/podcasts/510289/planet-money https://www.csmonitor.com/USA https://www.csmonitor.com/layout/set/text/Business/2026/1203/x
https://www.cbc.ca/sports https://www.cbc.ca/lite/story/9.7476306 https://www.bbc.com/news https://www.bbc.com/ https://www.bbc.com/mundo.lite https://html.duckduckgo.com/html/?q=x https://notcnn.com/ https://www.cnn.com.example.com/ https://example.com/?u=https://www.cnn.com/ file:///tmp/x""".split()
ARTICLES = """https://www.stuff.co.nz/national/360123456/what-the-rangers-say https://www.theguardian.com/world/2026/dec/30/kauri-dieback-found-in-ranges https://arstechnica.com/gadgets/2026/12/the-last-powerbook-g4/ https://example.com/a-story-about-the-kauri?ref=front
https://www.nzherald.co.nz/nz/kauri-dieback-found/ABCDEF1234567/ https://www.abc.net.au/news/2026-12-30/kauri-dieback-found/106123456 https://lite.cnn.com/2026/12/22/entertainment/clint-eastwood-death""".split()
NO_ARTICLES = """https://example.com/ https://www.cnn.com/world https://www.bbc.com/news/world/asia https://example.com/tag/a-story-about-the-kauri https://example.com/search/?q=a-story-about-the-kauri https://example.com/pictures/a-story-about-the-kauri.jpg https://example.com/2026/12/ https://example.com/?p=a-b-c-d-e
https://example.com/video/what-the-rangers-say-of-it https://example.com/#a-story-about-the-kauri""".split()
bad = looked = 0


def ok(good, what):
    global bad, looked
    if not good: print("   BAD: " + what)
    bad += not good; looked += 1


rows = [l.split() for l in EDITIONS.strip().splitlines()]
with tempfile.TemporaryDirectory() as t:
    open(t + "/spy.c", "w").write(SPY)
    flags = shlex.split(subprocess.run("pkg-config --cflags --libs webkit2gtk-4.1 libxml-2.0", shell=True, capture_output=True, text=True).stdout)
    subprocess.run(["cc", "-O0", "-std=gnu11", "-w", "-I", ROOT + "/browser", "-o", t + "/spy", t + "/spy.c", ROOT + "/browser/reader.c", *flags, "-lm"], check=True)
    every = [r[0] for r in rows] + [r[1] for r in rows] + NONE + ARTICLES + NO_ARTICLES + MORE
    said = dict(zip(every, (l.split("\t") for l in subprocess.run([t + "/spy"], input="\n".join(every) + "\n", capture_output=True, text=True, check=True).stdout.splitlines())))
for full, light, back in rows:
    ok(said[full][0] == light, f"{full} in the light edition is {said[full][0]}"); ok(said[light][1] == back, f"{light} in the full one is {said[light][1]}"); ok(said[light][0] == "-", f"{light} is the light one already, not {said[light][0]}")
for u in NONE: ok(said[u][0] == "-", f"{u} has no light page, not {said[u][0]}")
for u in MORE: ok(said[u][1] == u[:-5], f"{u} in the full one is {said[u][1]}")
for u in ARTICLES: ok(said[u][2] == "1", u + " looks like an article's")
for u in NO_ARTICLES: ok(said[u][2] == "0", u + " doesn't look like an article's")

if "--online" in sys.argv[1:]:
    for u in sorted({r[1] for r in rows} | set(MORE)):
        try:
            r = urllib.request.urlopen(urllib.request.Request(u, headers={"User-Agent": "Mozilla/5.0 (X11; Linux) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15"}), timeout=30)
            size = len(r.read()); print(f"   {r.status}  {size / 1024:6.0f} KB  {u}" + (f"  -> {r.url}" if r.url != u else "")); ok(r.status == 200 and size > 1000, u)
        except OSError as e:
            if getattr(e, "code", 0) == 403: print(f"   403              {u}  (it's there, but not for a program like this one: look at it in the Browser)")
            else: ok(False, f"{u}: {e}")
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
