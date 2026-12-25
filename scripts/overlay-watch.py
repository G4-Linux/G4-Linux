#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""overlay-watch: what Gentoo has, and G4 Linux doesn't yet, for the packages of overlay/.

This repository comes before Gentoo's: when both have the same version, ours is installed, whatever
Gentoo's revision is. So a fix that Gentoo makes in a revision never reaches a G4 by itself. This asks
Gentoo's public pages, for every package here that Gentoo has too:

  1. versions newer than ours, stable or for testing (packages.gentoo.org);
  2. whether the ebuild that ours was made from has changed, or has a newer revision
     (packages.gentoo.org, and the ebuild itself from Gentoo's mirror at github.com);
  3. open bugs of Gentoo's security team that name the package (bugs.gentoo.org).

What has been looked at is kept in scripts/overlay-watch.txt, with the reason why it isn't taken; only
what isn't there is told. Some things none of these pages tell, such as a fix that a package's makers have
taken but not released yet: for them a package has a day in the list ("again:2027-01-31"), and from that
day on it's told, until somebody has looked at it. Run it with every update:

  python3 scripts/overlay-watch.py                      what's new, as text
  python3 scripts/overlay-watch.py --seen CATEGORY/PACKAGE "why" [YYYY-MM-DD]
                                                        it's looked at: keep that, with why, and when to look again

Read-only: plain requests for public pages, with a generic name; one that refuses is left alone.
Only Python's own library. Ends with 0: nothing new, 1: something new, 2: a source didn't answer."""
import datetime
import glob
import hashlib
import json
import os
import re
import sys
import time
import urllib.error
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEPT = os.path.join(ROOT, "scripts/overlay-watch.txt")
OWN = re.compile(r"^(g4linux|acct-group|acct-user|profiles|metadata|eclass|licenses)/|^sys-kernel/g4linux-")
ELSEWHERE = {"net-libs/webkit-gtk": "scripts/security/webkit-watch.py"}
HEAD = """# What scripts/overlay-watch.py has shown and somebody has looked at. For each package:
#   category/package | Gentoo's ebuild that ours was compared with | its sum | newer versions and bugs that were looked at, and the day to look again | why
# Written by: scripts/overlay-watch.py --seen CATEGORY/PACKAGE "why" [YYYY-MM-DD]
"""


def get(url):
    """The page, or None if it isn't there."""
    for again in (0, 1):
        time.sleep(0.3)
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "overlay-watch/1"}), timeout=60) as r:
                return r.read()
        except urllib.error.HTTPError as e:
            if e.code == 404:
                return None
            if again or e.code in (401, 403, 429):
                raise
        except OSError:
            if again:
                raise
        time.sleep(5)


SUFFIX = {"alpha": -4, "beta": -3, "pre": -2, "rc": -1, "": 0, "p": 1}


def order(v):
    """A version as something to compare, near enough to Gentoo's rules for the versions there are."""
    m = re.fullmatch(r"(\d+(?:\.\d+)*)([a-z]?)((?:_(?:alpha|beta|pre|rc|p)\d*)*)(?:-r(\d+))?", v)
    if not m:
        return ((-1,), "", ((0, 0),), 0)
    ends = [(SUFFIX[a], int(b or 0)) for a, b in re.findall(r"_([a-z]+)(\d*)", m[3])]
    return (tuple(int(n) for n in m[1].split(".")), m[2], tuple(ends + [(0, 0)]), int(m[4] or 0))


def plain(v):
    return re.sub(r"-r\d+$", "", v)


def concerns(summary, cp, mine):
    """Whether a security bug's summary names this package, and not only versions older than ours ("<dev-libs/x-{1.2.3,1.3.1-r1}: ...")."""
    said = re.findall(rf"(<?)(?<![\w/-]){re.escape(cp)}(?![\w/]|-[a-z])(?:-(\{{[^}}]*\}}|[\w.]+(?:-r\d+)?))?", summary)
    for less, versions in said:
        fixed = [v.strip() for v in versions.strip("{}").split(",") if v.strip()]
        if not less or not fixed:
            return True
        last = max(fixed, key=order)
        # (a revision of Gentoo's of the version we have: ours has a higher number, but not what's in it)
        if order(plain(last)) > order(plain(mine)) or (plain(last) == plain(mine) and last != plain(last)):
            return True
    return False


def ours():
    """category/package -> our newest version"""
    out = {}
    for path in glob.glob(os.path.join(ROOT, "overlay/*/*/*.ebuild")):
        cat, pkg, name = path.split("/")[-3:]
        cp, v = f"{cat}/{pkg}", name[len(pkg) + 1:-len(".ebuild")]
        if not OWN.match(cp) and v != "9999" and (cp not in out or order(v) > order(out[cp])):
            out[cp] = v
    return out


def kept():
    out = {}
    if os.path.exists(KEPT):
        for line in open(KEPT, encoding="utf-8"):
            if line.strip() and not line.startswith("#"):
                cp, ebuild, total, seen, why = (x.strip() for x in line.split("|", 4))
                out[cp] = dict(ebuild=ebuild, sum=total, seen=seen.split(), why=why)
    return out


def keep(table):
    with open(KEPT, "w", encoding="utf-8") as f:
        f.write(HEAD)
        for cp, k in sorted(table.items()):
            f.write(f"{cp} | {k['ebuild']} | {k['sum']} | {' '.join(k['seen'])} | {k['why']}\n")


def again(seen):
    """The day on which a package is to be looked at again, or None. (A day that isn't one is an error, or it would never come.)"""
    days = [x[6:] for x in seen if x.startswith("again:")]
    try:
        return min(map(datetime.date.fromisoformat, days)) if days else None
    except ValueError as e:
        sys.exit(f"{KEPT}: {e}")


def bugs():
    d = json.loads(get("https://bugs.gentoo.org/rest/bug?product=Gentoo%20Security&component=Vulnerabilities&resolution=---&include_fields=id,summary"))
    return d["bugs"]


def gentoo(cp, mine):
    """What Gentoo has: newer versions, the ebuild of our version with the highest revision ("" if there's none), its sum; None if Gentoo hasn't the package."""
    page = get(f"https://packages.gentoo.org/packages/{cp}.json")
    if page is None:
        return None
    versions = [v["version"] for v in json.loads(page)["versions"] if "9999" not in v["version"]]
    newer = sorted((v for v in versions if order(plain(v)) > order(plain(mine))), key=order)
    same = sorted((v for v in versions if plain(v) == plain(mine)), key=order)
    if not same:
        return newer, "", ""
    text = get(f"https://raw.githubusercontent.com/gentoo/gentoo/master/{cp}/{cp.split('/')[1]}-{same[-1]}.ebuild")
    # (the keywords and the year change without anything for us in it)
    text = b"\n".join(x for x in (text or b"").splitlines() if not re.match(rb"\s*KEYWORDS=|# Copyright", x))
    return newer, same[-1], hashlib.sha256(text).hexdigest()[:16]


def main():
    args = sys.argv[1:]
    seen_now = args[1] if len(args) in (3, 4) and args[0] == "--seen" else None
    if args and not seen_now:
        sys.exit(__doc__)
    mine, table, failed, told, today = ours(), kept(), [], 0, datetime.date.today()
    days = {cp: again(k["seen"]) for cp, k in table.items()}
    if seen_now and seen_now not in mine:
        sys.exit(f"overlay/ has no {seen_now}")
    day = days.get(seen_now)
    if len(args) == 4:
        day = datetime.date.fromisoformat(args[3])
    elif day and day <= today:      # (it has come, and this is the look; one that's still to come stays)
        day = None
    try:
        open_bugs = bugs()
    except (OSError, ValueError, KeyError) as e:
        open_bugs = []
        failed.append(f"bugs.gentoo.org: {e}")
    for cp in [seen_now] if seen_now else sorted(mine):
        if cp in ELSEWHERE:
            print(f"{cp}: {ELSEWHERE[cp]} watches it")
            continue
        try:
            there = gentoo(cp, mine[cp])
        except (OSError, ValueError, KeyError) as e:
            failed.append(f"{cp}: {e}")
            continue
        if there is None:       # only ours
            continue
        newer, ebuild, total = there
        named = [b for b in open_bugs if concerns(b["summary"], cp, mine[cp])]
        if seen_now:
            table[cp] = dict(ebuild=ebuild or "-", sum=total or "-", seen=newer + [f"bug:{b['id']}" for b in named] + ([f"again:{day}"] if day else []), why=args[2])
            keep(table)
            print(f"{cp}: kept")
            continue
        k = table.get(cp, dict(ebuild="", sum="", seen=[], why=""))
        new = []
        if newer and newer[-1] not in k["seen"]:
            new.append("newer: " + ", ".join(v for v in newer if v not in k["seen"]))
        if ebuild and ebuild != k["ebuild"]:
            new.append(f"Gentoo's {ebuild} hasn't been compared" + (f" (last: {k['ebuild']})" if k["ebuild"] else ""))
        elif ebuild and total != k["sum"]:
            new.append(f"Gentoo's {ebuild} has changed since it was compared")
        new += [f"bug {b['id']}: {b['summary']}" for b in named if f"bug:{b['id']}" not in k["seen"]]
        if days.get(cp) and days[cp] <= today:
            new.append(f"to be looked at again since {days[cp]}")
        if new:
            told += 1
            print(f"{cp} {mine[cp]}\n  " + "\n  ".join(new) + (f"\n  ({k['why']})" if k["why"] else ""))
    for f in failed:
        print("NO ANSWER " + f)
    if not seen_now:
        print(f"{len(mine)} packages of overlay/ looked at, {told} with something new")
    return 2 if failed else 1 if told else 0


if __name__ == "__main__":
    sys.exit(main())
