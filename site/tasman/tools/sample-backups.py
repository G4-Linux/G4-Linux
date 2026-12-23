#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A week of made-up backups, for the launch page's picture of Backups (shoot-apps.sh backups):

    python3 site/tasman/tools/sample-backups.py FOLDER HOME

FOLDER/disk has the sample home's Documents, Music and Pictures as they were on each of those days (links to the same files, but
for an itinerary that was shorter then), and FOLDER/engine answers in g4-backup's place, for the window alone. Nothing is
backed up, and no disk is touched."""
import datetime
import os
import shutil
import sys

D, HOME = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
# (the screen's own day, with the hours a daily backup finds the disk there; its clock starts at nine minutes past ten)
DAY = datetime.datetime.strptime(open(os.path.join(HOME, ".day")).read().strip(), "%Y-%m-%d")
WHEN = [DAY + datetime.timedelta(days=-d, hours=h, minutes=m) for d, h, m in (
    (0, 9, 31), (1, 9, 4), (2, 9, 12), (3, 9, 27), (4, 9, 8), (6, 10, 41), (12, 9, 16), (19, 9, 33))]
CHANGED = "Tasman Itinerary.txt"

if os.path.exists(D):
    if not os.path.exists(os.path.join(D, "engine")):
        sys.exit("sample-backups: %s isn't a folder of mine" % D)
    shutil.rmtree(D)
# (as big as such documents are; in the home too, or they'd have "changed since". The others' homes share the files: a new one each)
for f, size in (("Bach Roster.ods", 14213), ("Budget 2027.ods", 23871), ("Garden Plan.odt", 19402)):
    p = os.path.join(HOME, "Documents", f)
    if os.path.exists(p) and os.path.getsize(p) < 1000:
        was = os.stat(p).st_mtime
        os.unlink(p)
        with open(p, "wb") as out:
            out.truncate(size)
        os.utime(p, (was, was))
snaps = []
for i, t in enumerate(WHEN):
    name = t.strftime("%Y-%m-%d-%H%M%S")
    at = os.path.join(D, "disk", name, "home", "aroha")
    os.makedirs(at)
    for f in ("Documents", "Music", "Pictures"):
        shutil.copytree(os.path.join(HOME, f), os.path.join(at, f), copy_function=os.link, symlinks=True)
    for d, folders, _ in os.walk(at, topdown=False):      # (a folder that a picture before this one wrote in, by the real clock)
        if os.stat(d).st_mtime > t.timestamp():
            os.utime(d, (t.timestamp() - 26 * 3600, t.timestamp() - 26 * 3600))
    p = os.path.join(at, "Documents", CHANGED)
    if i > 1:                                    # (planned a day at a time: two lines fewer for each day further back)
        lines = open(p, encoding="utf-8").read().splitlines(True)
        os.unlink(p)
        with open(p, "w", encoding="utf-8") as f:
            f.write("".join(lines[:max(4, len(lines) - 2 * (i - 1))]))
        os.utime(p, (t.timestamp() - 7200, t.timestamp() - 7200))
    snaps.append((name, int(t.timestamp())))
with open(os.path.join(D, "status"), "w", encoding="utf-8") as f:
    f.write("configured=1\nconnected=1\nlabel=Aroha\u2019s Backups\nevery=daily\nresult=ok\nbackups=%d\nlast=%d\noldest=%d\n"
            "size=250059350016\nfree=188743680000\n" % (len(snaps), snaps[0][1], snaps[-1][1]))
with open(os.path.join(D, "browse"), "w") as f:
    f.write("ready %s/disk\nhome home/aroha\n" % D + "".join("snap %s %d 0 0\n" % s for s in reversed(snaps)) + "end\n")
with open(os.path.join(D, "engine"), "w") as f:
    f.write('#!/bin/sh\n# (what g4-backup says when its disk is there, until the window has read it)\ncase "$1" in\n'
            'status) cat "%s/status" ;;\nbrowse) cat "%s/browse"; exec cat > /dev/null ;;\nesac\n' % (D, D))
os.chmod(os.path.join(D, "engine"), 0o755)
print("sample-backups: %d days in %s" % (len(snaps), D))
