#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Which Gentoo repository this is, by what's in it: Software Update fetches it again only if the Mac's is another one.

  repos-id.py TREE             prints its ID, and how many folders it has at the first two levels
  repos-id.py TREE --write     and writes both to TREE/metadata/g4linux-snapshot, which goes to the Macs with it

The ID is a SHA-512 over every file's and link's path and content, sorted. So two trees with the same ID are the same, whatever
their dates, and any change at all makes another ID. (Portage's own metadata/timestamp isn't enough: the build root changes an
eclass and adds the ebuilds' metadata, with Gentoo's date as it was.)

A Mac can't go through 133,000 files to see whether they're still all there. It counts the folders of the first two levels
(categories and packages) that are no newer than the snapshot file (g4-update's have_gentoo): one that's gone, added, or had a
file put in or taken out since makes another number. So that file gets the date of the newest of them.
"""
import hashlib
import os
import sys

NAME = "metadata/g4linux-snapshot"
LEFT_OUT = {".git", "distfiles"}             # (release.sh's archive has neither)


def snapshot(tree):
    lines, folders, newest = [], 0, 0
    top = os.fsencode(tree.rstrip("/"))
    for at, dirs, files in os.walk(top):
        dirs[:] = [d for d in dirs if os.fsdecode(d) not in LEFT_OUT]
        where = os.path.relpath(at, top)
        deep = 0 if where == b"." else where.count(b"/") + 1
        if deep in (1, 2) and where.split(b"/")[0] != b"metadata":
            folders += 1
            newest = max(newest, os.stat(at).st_mtime)
        for f in files + [d for d in dirs if os.path.islink(os.path.join(at, d))]:
            path = os.path.join(at, f)
            name = os.path.normpath(os.path.join(where, f))
            if name == NAME.encode() or f.decode(errors="replace") in LEFT_OUT:
                continue
            if os.path.islink(path):
                what = b"link " + os.readlink(path)
            else:
                with open(path, "rb") as g:
                    what = hashlib.sha512(g.read()).hexdigest().encode()
            lines.append(name + b"\0" + what + b"\n")
    return hashlib.sha512(b"".join(sorted(lines))).hexdigest(), folders, newest


def main(tree, write):
    if not os.path.isdir(os.path.join(tree, "metadata")) or not os.path.isdir(os.path.join(tree, "profiles")):
        sys.exit(f"repos-id: {tree} is no repository")
    name, folders, newest = snapshot(tree)
    if write:
        at = os.path.join(tree, NAME)
        with open(at + ".new", "w") as f:
            f.write(f"{name} {folders}\n")
        os.chmod(at + ".new", 0o644)
        os.utime(at + ".new", (int(newest) + 1, int(newest) + 1))
        os.replace(at + ".new", at)
    print(name, folders)


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "--write"]
    if len(args) != 1:
        sys.exit("usage: repos-id.py TREE [--write]")
    main(args[0], "--write" in sys.argv)
