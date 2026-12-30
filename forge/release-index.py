#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The package index of a G4 Linux release, as Portage reads it from GitHub.

GitHub's release files have no folders, and an update releases only what changed: so the
index's header gives GitHub's download address (Portage's URI), each package is a flat
file, and each PATH names the GitHub release the file is in. A Mac fetches each package
from URI + "/" + PATH.

  release-index.py same PREVIOUS-INDEX STAGE
      Of the packages staged (STAGE/CHOSEN: cpv, build time, path), set aside those the
      previous release already has, as built: their files are removed from STAGE and
      their names listed in STAGE/SAME.

  release-index.py write STAGE OUT TAG BASE [PREVIOUS-TAG PREVIOUS-INDEX]
      Move STAGE's packages (indexed in STAGE/Packages) into OUT as flat files under
      TAG, and write OUT/Packages: these, and in an update the ones set aside, from the
      previous index (whose PATHs, before 2026.12.1, named no release).

  release-index.py programs INDEX DISC-ROOT BUILD-ROOT
      For the App Store's search, which goes beyond its shelves: say in INDEX what each package
      is, from the system it's installed in, that very build of it. DESC: its description, as
      Portage has it in an index. PROGRAMS: what it brings to start, its entries in Applications
      (NAME.desktop), then its commands. Only programs have that: not a library or a part of one
      for another program, nor what's on the disc (each Mac has it). (Portage passes over it.)
"""
import os
import re
import shutil
import sys


def blocks_of(text):
    """The header block and the package blocks of an index."""
    blocks = [b for b in text.strip("\n").split("\n\n") if b.strip()]
    return blocks[0], blocks[1:]


def fields(block):
    return dict(line.split(": ", 1) for line in block.splitlines() if ": " in line)


def flat_name(path):
    return re.sub(r"[^A-Za-z0-9._-]", "_", path.replace("/", "--"))


def same(previous_index, stage):
    _, old = blocks_of(open(previous_index).read())
    had = {(f.get("CPV"), f.get("BUILD_TIME", "")) for f in map(fields, old)}
    kept, unchanged = [], []
    for line in open(os.path.join(stage, "CHOSEN")):
        cpv, built, path = line.rstrip("\n").split("\t")
        if (cpv, built) in had:
            os.remove(os.path.join(stage, path))
            unchanged.append(cpv)
        else:
            kept.append(cpv)
    with open(os.path.join(stage, "SAME"), "w") as f:
        f.write("".join(c + "\n" for c in unchanged))
    print(f"   {len(kept)} new or rebuilt, {len(unchanged)} as they were")
    return kept, unchanged


def write(stage, out, tag, base, previous_tag="", previous_index=""):
    header, entries = blocks_of(open(os.path.join(stage, "Packages")).read())
    moved = []
    for i, block in enumerate(entries):
        path = fields(block)["PATH"]
        flat = flat_name(path)
        shutil.move(os.path.join(stage, path), os.path.join(out, flat))
        entries[i] = re.sub(r"^PATH: .*$", f"PATH: {tag}/{flat}", block, flags=re.M)
        moved.append(flat)
    if previous_tag:
        old_header, old = blocks_of(open(previous_index).read())
        unchanged = set(open(os.path.join(stage, "SAME")).read().split())
        for block in old:
            if fields(block).get("CPV") not in unchanged:
                continue
            if "URI" not in fields(old_header):
                block = re.sub(r"^PATH: ", f"PATH: {previous_tag}/", block, flags=re.M)
            entries.append(block)
    entries.sort(key=lambda b: fields(b)["CPV"])
    header = re.sub(r"^PACKAGES: .*$", f"PACKAGES: {len(entries)}", header, flags=re.M)
    header = re.sub(r"^URI: .*\n?", "", header, flags=re.M).rstrip("\n") + f"\nURI: {base}"
    with open(os.path.join(out, "Packages"), "w") as f:
        f.write("\n\n".join([header] + entries) + "\n")
    print(f"   the index lists {len(entries)} packages, {len(moved)} of them in {tag}")
    return entries, moved


# What other programs are made of: Gentoo's categories of libraries and modules, and what's called lib-something. (One of these
# with an entry in Applications is a program all the same.)
PARTS = re.compile(r"[^/]*-libs/|dev-(cpp|java|libs|lua|perl|python|qt|ruby)/|(app-alternatives|app-eselect|virtual|acct-user|acct-group)/|[^/]+/lib")
# A command that tells a compiler where a library is starts nothing.
FOR_COMPILERS = re.compile(r".*-config(-[0-9.]+)?(\.pl)?$|(powerpc|powerpc64)-.*-linux-")


def programs_of(root, cpv):
    """What the package installed in a system brings to start: its entries in Applications, and its commands."""
    entries, commands = [], []
    with open(os.path.join(root, "var/db/pkg", cpv, "CONTENTS"), errors="replace") as f:
        for line in f:
            m = re.match(r"(?:obj|sym) (/usr/share/applications/([^/]+\.desktop)|(?:/usr)?/(?:bin|games)/([^/ ]+))(?: |$)", line)
            if not m:
                continue
            if m[3]:
                if not FOR_COMPILERS.match(m[3]) and m[3] not in commands:
                    commands.append(m[3])
                continue
            try:
                text = open(os.path.join(root, m[1].lstrip("/")), errors="replace").read()
            except OSError:
                continue
            main = text.split("[Desktop Entry]", 1)[-1].split("\n[", 1)[0]
            # (one that shows on another desktop alone doesn't show here)
            if not re.search(r"(?mi)^((NoDisplay|Hidden)\s*=\s*true|OnlyShowIn\s*=)", main) and " " not in m[2]:
                entries.append(m[2])
    return entries, commands


def programs(index, disc, build):
    header, entries = blocks_of(open(index).read())
    known = said = 0
    for i, block in enumerate(entries):
        f = fields(block)
        for root in (disc, build):
            folder = os.path.join(root, "var/db/pkg", f["CPV"])
            try:
                same_build = open(os.path.join(folder, "BUILD_TIME")).read().strip() == f.get("BUILD_TIME")
            except OSError:
                same_build = False
            if same_build:
                break
        else:
            continue                # (what an earlier index said of it stays)
        known += 1
        lines = [line for line in block.splitlines() if not line.startswith(("DESC: ", "PROGRAMS: "))]
        with open(os.path.join(folder, "DESCRIPTION"), errors="replace") as d:
            about = " ".join(d.read().split())
        if about:
            lines.append(f"DESC: {about}")
        if root == build:
            menu, commands = programs_of(root, f["CPV"])
            if menu or commands and not PARTS.match(f["CPV"]):
                lines.append("PROGRAMS: " + " ".join(menu + commands))
                said += 1
        entries[i] = "\n".join(lines)
    with open(index + ".new", "w") as out:
        out.write("\n\n".join([header] + entries) + "\n")
    os.replace(index + ".new", index)
    print(f"   {said} programs beyond the disc's, for the App Store's search; {len(entries) - known} of {len(entries)} packages aren't installed here to look at")
    return known, said


if __name__ == "__main__":
    if len(sys.argv) >= 4 and sys.argv[1] == "same":
        kept, _ = same(sys.argv[2], sys.argv[3])
        sys.exit(0 if kept else "nothing has changed since the last release")
    elif len(sys.argv) in (6, 8) and sys.argv[1] == "write":
        write(*sys.argv[2:])
    elif len(sys.argv) == 5 and sys.argv[1] == "programs":
        programs(*sys.argv[2:])
    else:
        sys.exit(__doc__)
