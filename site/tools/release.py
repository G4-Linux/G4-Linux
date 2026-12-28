#!/usr/bin/env python3
"""Look up G4 Linux's latest GitHub release and write site/data/release.json.

    python3 site/tools/release.py            (site/update.sh runs it)

Uses the GitHub CLI (gh). With no release yet, it records "latest": null and
the page says the first release is coming. If gh is missing or GitHub can't
be reached, it leaves release.json as it was.
"""
import datetime
import json
import os
import re
import subprocess
import sys

REPO = "G4-Linux/G4-Linux"
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data", "release.json")


def history():
    """Every release (vVERSION) and package update (packages-VERSION-uN; packages-VERSION.N
    for 2026.12.x, whose versions all have three parts) as it went out:
    GitHub's own publish time and notes, newest first, for the Releases page. A held
    release (still a pre-release) isn't out yet, so it isn't listed."""
    try:
        p = subprocess.run(["gh", "api", "repos/%s/releases?per_page=100" % REPO],
                           capture_output=True, text=True, timeout=60)
        rels = json.loads(p.stdout) if p.returncode == 0 else None
    except (OSError, subprocess.TimeoutExpired, ValueError):
        rels = None
    if rels is None:      # GitHub unreachable: keep what the last run found
        try:
            return json.load(open(OUT, encoding="utf-8")).get("history", [])
        except (OSError, ValueError):
            return []
    out = []
    for r in rels:
        tag = r.get("tag_name", "")
        m = re.match(r"^v(\d{4}(?:\.\d+){0,2})$", tag)
        u = re.match(r"^packages-(\d{4}(?:\.\d+){0,2})-u(\d+)$", tag) or \
            re.match(r"^packages-(2026\.\d+\.\d+)\.(\d+)$", tag)
        if r.get("draft") or not r.get("published_at") or not (m or u):
            continue
        if m and r.get("prerelease"):
            continue
        out.append({"kind": "release" if m else "update",
                    "version": (m or u).group(1), "update": int(u.group(2)) if u else None,
                    "name": r.get("name") or tag, "published": disc_day(r) if m else r["published_at"],
                    "url": r.get("html_url"), "notes": r.get("body") or ""})
    out.sort(key=lambda x: x["published"], reverse=True)
    return out


def disc_day(r):
    """When a release's disc went up, if that was after the release itself: a new disc
    (27.1) takes the old one's place in the same release, whose own date stays."""
    days = [a.get("created_at") or a.get("createdAt") or "" for a in r.get("assets", [])
            if a.get("name", "").lower().endswith(".iso")]
    own = r.get("published_at") or r.get("publishedAt") or ""
    return max(days + [own])


def main():
    try:
        p = subprocess.run(
            ["gh", "release", "view", "-R", REPO, "--json",
             "tagName,name,publishedAt,url,assets,isPrerelease"],
            capture_output=True, text=True, timeout=60)
    except (OSError, subprocess.TimeoutExpired) as e:
        print("release: can't run gh (%s); keeping release.json" % e, file=sys.stderr)
        return
    if p.returncode != 0:
        if "release not found" in p.stderr.lower():
            latest = None
        else:
            print("release: gh failed (%s); keeping release.json" % p.stderr.strip(), file=sys.stderr)
            return
    else:
        r = json.loads(p.stdout)
        isos = [a for a in r.get("assets", []) if a.get("name", "").lower().endswith(".iso")]
        iso = max(isos, key=lambda a: a.get("size", 0)) if isos else None
        latest = {
            "tag": r.get("tagName"),
            "name": r.get("name") or r.get("tagName"),
            "published": disc_day(r)[:10],
            "url": r.get("url"),
            "prerelease": bool(r.get("isPrerelease")),
            "iso": {"name": iso["name"], "size": iso.get("size", 0), "url": iso.get("url")} if iso else None,
        }
    data = {"checked": datetime.date.today().isoformat(), "latest": latest, "history": history()}
    with open(OUT, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=1)
        f.write("\n")
    print("release: %s" % (latest["name"] if latest else "none yet"))


if __name__ == "__main__":
    main()
