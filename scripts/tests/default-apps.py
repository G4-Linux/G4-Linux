#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A kind of file that two of our programs can open has a line in mimeapps.list that says which one does: without it,
it's whichever comes first in a list that nobody ordered.   scripts/tests/default-apps.py [TREE]"""
import collections
import pathlib
import sys

tree = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[2])
claims, lists, bad = collections.defaultdict(set), {}, 0
for f in sorted((tree / "apps").glob("*/*.desktop")):
    for line in f.read_text(encoding="utf-8").splitlines():
        if line.startswith("MimeType="):
            for kind in filter(None, line[9:].split(";")):
                claims[kind].add(f.name)
for line in (tree / "branding/desktop/mimeapps.list").read_text(encoding="utf-8").splitlines():
    if "=" in line and not line.startswith("#"):
        kind, program = line.split("=", 1)
        lists.setdefault(kind, program.split(";")[0])
for kind, programs in sorted(claims.items()):
    if len(programs) > 1 and kind not in lists:
        print(f"FAIL  {kind}: {' or '.join(sorted(programs))}?")
        bad += 1
print(f"{bad} kinds of file open in whichever comes first" if bad else f"ok    {len(claims)} kinds of file: each has one program that opens it")
sys.exit(bad > 0)
