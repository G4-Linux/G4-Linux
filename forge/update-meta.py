#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""update.json for a release: what Software Update reads at releases/latest/download.

  update-meta.py OUT POLICY PREVIOUS VERSION REVISION BINHOST REPOS NOTES NAME SHOWN DOWNLOAD INSTALLED INDEX \
                 [REPOS_SIZE SETTINGS SETTINGS_SIZE GENTOO]
  update-meta.py --images UPDATE.JSON LIST...      names these images (forge/update-image.py) for the release they're of;
                 sign UPDATE.JSON again after it. Until then Software Update takes the packages everywhere

OUT        the update.json to write (unsigned; release.sh signs it)
POLICY     forge/update-policy.conf
PREVIOUS   the update.json published now (latest/download/update.json), or "" for none:
           the other lines' newest releases are carried over from it, so release.sh checks
           its signature first
VERSION, REVISION, BINHOST, REPOS   this release (as release.sh had them)
NOTES      the notes' first paragraph
NAME, SHOWN   "G4 Linux 28 Central", "28" (os-release's PRETTY_NAME and VERSION)
DOWNLOAD, INSTALLED   bytes: all its packages, and the installed system (for the space check)
INDEX      its list of packages (out/release/VERSION/packages/Packages)
REPOS_SIZE   bytes: the package settings, REPOS
SETTINGS, SETTINGS_SIZE, GENTOO   the address of G4 Linux's part of them by itself, its bytes, and the ID of the Gentoo
           part it goes with (forge/repos-id.py): a Mac that has that one needs no other. "" "" "": the release has none

Format 2 (installer/g4-update-pick reads it): "releases" lists each line's newest release
with "from", the oldest version that may take it in place (POLICY). The top-level fields are
the legacy line's newest release, for Software Update as 2026.12.x has it, which reads only
those: so it never offers a 2026.12.x Mac anything but its own line. "install" is the newest
release, for Macs that can't reach it in place. "indexes" gives the SHA-512 of each
release's list of packages, by its BINHOST: Portage's index has no signature of its own, and
Macs use only the one named here (installer/g4-index). Every release's stays, for the Macs
installed from its disc that haven't updated yet.

"made" is when this file was made (seconds since 1970): a Mac that has seen a newer one takes
no older (g4-update), so an old file, still signed, can't be put back in its place.

It refuses to write a file whose top isn't the legacy line, or a release whose line POLICY
doesn't name.
"""
import hashlib
import json
import os
import re
import sys
import time


def key(v):
    return tuple(int(p) if p.isdigit() else 0 for p in str(v).split("."))


def line(v):
    return str(v).split(".")[0]


def read_policy(path):
    p = {"legacy": None, "from": {}, "install": "https://g4linux.com/#download"}
    for raw in open(path):
        words = re.sub(r"(^|\s)#.*$", "", raw).split()      # (a URL's # is not a comment)
        if not words:
            continue
        if words[0] == "legacy" and len(words) == 2:
            p["legacy"] = words[1]
        elif words[0] == "from" and len(words) == 3:
            p["from"][words[1]] = words[2]
        elif words[0] == "install" and len(words) == 2:
            p["install"] = words[1]
        else:
            sys.exit(f"update-meta: can't read this line of {path}: {raw.strip()}")
    if not p["legacy"]:
        sys.exit(f"update-meta: {path} names no legacy line")
    return p


def published(path):
    """The releases the file published now describes (format 1: its top only)."""
    if not path or not os.path.exists(path):
        return []
    d = json.load(open(path))
    out = [e for e in d.get("releases", []) if isinstance(e, dict) and e.get("version")] \
        if int(d.get("format", 1) or 1) >= 2 else []
    if d.get("version") and not any(e["version"] == d["version"] for e in out):
        out.append({k: d[k] for k in ("version", "revision", "binhost", "repos", "notes") if k in d})
    return out


def main(out, policy, previous, version, revision, binhost, repos, notes, name, shown, download, installed, index,
         repos_size=0, settings="", settings_size=0, gentoo=""):
    p = read_policy(policy)
    this = {"version": version, "revision": int(revision), "binhost": binhost, "repos": repos,
            "notes": notes, "name": name, "shown": shown,
            "size": {"download": int(download or 0), "installed": int(installed or 0), "repos": int(repos_size or 0)}}
    if settings:
        if not re.fullmatch(r"[0-9a-f]{128}", gentoo) or int(settings_size) <= 0:
            sys.exit("update-meta: G4 Linux's own settings by themselves need their size and the ID of the Gentoo part they go with")
        this["settings"] = {"url": settings, "size": int(settings_size), "gentoo": gentoo}
    # One release a line, the newest: this one replaces its line's.
    by_line = {}
    for e in published(previous) + [this]:
        ln = line(e["version"])
        have = by_line.get(ln)
        if e is this or not have or (key(e["version"]), int(e.get("revision", 0))) > \
                (key(have["version"]), int(have.get("revision", 0))):
            by_line[ln] = dict(e)
    releases = []
    for ln, e in sorted(by_line.items(), key=lambda kv: key(kv[1]["version"]), reverse=True):
        if ln not in p["from"]:
            sys.exit(f"update-meta: {policy} doesn't say which Macs may take {ln}'s releases in place (from {ln} ...)")
        e["from"] = p["from"][ln]
        releases.append(e)
    legacy = by_line.get(p["legacy"])
    if not legacy:
        sys.exit(f"update-meta: no release of the legacy line {p['legacy']} to put at the top")
    # The safety this file exists for: the top, all Software Update before format 2 reads,
    # is the legacy line's own release, so those Macs never cross to another year in place.
    assert line(legacy["version"]) == p["legacy"]
    newest = releases[0]
    indexes = {}
    if previous and os.path.exists(previous):
        indexes.update(json.load(open(previous)).get("indexes") or {})
    indexes[binhost.rstrip("/")] = hashlib.sha512(open(index, "rb").read()).hexdigest()
    doc = {
        "version": legacy["version"], "revision": int(legacy.get("revision", 0)),
        "binhost": legacy["binhost"], "repos": legacy["repos"], "notes": legacy.get("notes", ""),
        "format": 2,
        "made": int(time.time()),
        "releases": releases,
        "indexes": indexes,
        "install": {"version": newest["version"], "name": newest.get("name") or "G4 Linux " + newest["version"],
                    "url": p["install"]},
    }
    json.dump(doc, open(out, "w"), indent=1)
    print(f"   update.json: {len(releases)} lines ({', '.join(e['version'] + (('.' + str(e['revision'])) if e.get('revision') else '') + ' from ' + e['from'] for e in releases)}); "
          f"Software Update before format 2 sees {legacy['version']}")


def images(path, lists):
    """The Macs an image is for take it instead of the packages, once this names it."""
    d = json.load(open(path))
    for l in lists:
        name = os.path.basename(l).removesuffix(".list")
        m = re.fullmatch(r"image-([\d.]+)-u(\d+)-from-u(\d+)-(up|smp)", name)
        e = m and next((e for e in d.get("releases", []) if (e["version"], int(e.get("revision", 0))) == (m[1], int(m[2]))), None)
        if not e:
            sys.exit(f"update-meta: {l} is for no release that {path} has")
        for f in (l + ".sig", l.removesuffix(".list") + ".data"):
            if not os.path.isfile(f):
                sys.exit(f"update-meta: {f} isn't there")
        e.setdefault("images", {})[name] = hashlib.sha512(open(l, "rb").read()).hexdigest()
    d["made"] = max(int(time.time()), d.get("made", 0))
    json.dump(d, open(path, "w"), indent=1)


if __name__ == "__main__":
    if len(sys.argv) > 3 and sys.argv[1] == "--images":
        sys.exit(images(sys.argv[2], sys.argv[3:]))
    if len(sys.argv) not in (14, 18):
        sys.exit(__doc__)
    main(*sys.argv[1:])
