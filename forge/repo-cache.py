#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# repo-cache.py REPOS [--stale]: whether each ebuild of REPOS/gentoo and REPOS/g4linux has its metadata stored
# (metadata/md5-cache), made from the ebuild and the eclasses as they are now: checked as Portage does, by their
# checksums. An ebuild without costs the Mac a second or more each time Portage first meets it. Ends with 1 if
# one hasn't. --stale: names them all, one a line, and always ends with 0.
import hashlib, os, sys

def md5(path, seen={}):
    if path not in seen:
        try:
            with open(path, "rb") as f: seen[path] = hashlib.md5(f.read()).hexdigest()
        except OSError: seen[path] = None
    return seen[path]

def without(repos, repo):
    top, out, n = os.path.join(repos, repo), [], 0
    # (an overlay's eclasses come before Gentoo's: masters = gentoo)
    eclasses = [os.path.join(repos, r, "eclass") for r in dict.fromkeys((repo, "gentoo"))]
    for cat in sorted(os.listdir(top)):
        if cat.startswith(".") or cat in ("metadata", "profiles", "eclass", "licenses", "scripts") or not os.path.isdir(os.path.join(top, cat)): continue
        for pn in sorted(os.listdir(os.path.join(top, cat))):
            d = os.path.join(top, cat, pn)
            if not os.path.isdir(d): continue
            for e in sorted(os.listdir(d)):
                if not e.endswith(".ebuild"): continue
                n += 1; name = f"{cat}/{e[:-7]}"
                try: entry = dict(l.rstrip("\n").split("=", 1) for l in open(os.path.join(top, "metadata", "md5-cache", name), errors="replace") if "=" in l)
                except OSError: out.append((name, "none")); continue
                if entry.get("_md5_") != md5(os.path.join(d, e)): out.append((name, "another ebuild's")); continue
                want = entry.get("_eclasses_", "").split("\t") if entry.get("_eclasses_") else []
                for ec, sum_ in zip(want[::2], want[1::2]):
                    have = next((s for s in (md5(os.path.join(x, ec + ".eclass")) for x in eclasses) if s), None)
                    if have != sum_: out.append((name, f"{ec}.eclass has changed")); break
    return n, out

if __name__ == "__main__":
    bad = 0
    for repo in ("gentoo", "g4linux"):
        n, out = without(sys.argv[1], repo); bad += len(out)
        if "--stale" in sys.argv:
            for name, why in out: print(f"{repo}\t{name}\t{why}")
        else: print(f"   {repo}: {n} ebuilds, {n - len(out)} with their metadata" + (f"; without: {', '.join(x for x, _ in out[:5])}{' ...' if len(out) > 5 else ''}" if out else ""))
        if not n: bad += 1; print(f"   {repo}: no ebuilds at all", file=sys.stderr)
    sys.exit(1 if bad and "--stale" not in sys.argv else 0)
