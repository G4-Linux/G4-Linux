#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Two made-up discs for the launch page's screenshots, in the forge VM: an audio CD (where its songs begin, for
aroha.c's drive, and what Music would have learnt of it online) and a small video DVD (an image that Videos reads
as a disc), both of Tasman's own photographs, credited on the page.

    HOME=the sample home  sample-discs.py cd CDFILE
    sample-discs.py dvd IMAGE

The people, the songs and the film are made up."""
import base64
import hashlib
import os
import pathlib
import subprocess
import sys

REPO = str(next(p for p in pathlib.Path(__file__).resolve().parents if (p / ".git").exists()))      # (a copy of this folder in out/ finds it too)
WALLS = os.environ.get("G4SITE_SRC", REPO) + "/branding/art/wallpapers/g4/large"
FONT = os.environ.get("G4SITE_ROOT", os.path.expanduser("~/work/site27/root")) + "/usr/share/fonts/inter/Inter-SemiBold.ttf"

CD = ("Harbour Songs", "Hana Morrison", 2026, [
    ("First Ferry", 214), ("Slack Water", 187), ("Boatshed", 241), ("Net Loft", 203), ("The Pilot's Daughter", 268),
    ("Mussels and Rain", 176), ("Leading Lights", 229), ("Rowing Home", 252), ("Harbour Song", 311)])


def run(cmd, **k):
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **k)


def cd(path):
    title, artist, year, songs = CD
    at, starts = 0, []
    for _, secs in songs:
        starts.append(at)
        at += secs * 75
    with open(path, "w") as f:
        f.write(" ".join(str(x) for x in starts + [at]) + "\n")
    # The disc's ID, as Music works it out (cd.c disc_id), and what it keeps of a disc once it's looked it up.
    s = "%02X%02X%08X" % (1, len(songs), at + 150)
    s += "".join("%08X" % (starts[i - 1] + 150 if i <= len(songs) else 0) for i in range(1, 100))
    disc = base64.b64encode(hashlib.sha1(s.encode()).digest()).decode().translate(str.maketrans("+/=", "._-"))
    d = os.path.join(os.environ["HOME"], ".cache/g4linux/music")
    os.makedirs(os.path.join(d, "covers"), exist_ok=True)
    with open(os.path.join(d, "cds.ini"), "w", encoding="utf-8") as f:
        f.write("[%s]\ntitle=%s\nartist=%s\nyear=%d\ntitles=%s;\n" % (disc, title, artist, year, ";".join(t for t, _ in songs)))
    cover = os.path.join(d, "covers", hashlib.md5(("cd:" + disc).encode()).hexdigest())
    run(["convert", os.path.join(WALLS, "totaranui.jpg"), "-gravity", "east", "-crop", "1100x1100+60+0", "+repage", "-resize", "600x600",
         "-font", FONT, "-gravity", "southwest", "-fill", "#ffffff", "-pointsize", "58", "-annotate", "+36+74", title,
         "-pointsize", "30", "-annotate", "+38+36", artist, "-quality", "90", "jpg:" + cover + ".jpg"])
    print("a CD: %s, %d songs, %s; its cover %s.jpg" % (title, len(songs), disc, cover))


def dvd(image):
    """One film of five photographs, 20 seconds each and a chapter each, with two sound tracks."""
    d = image + ".tmp"
    run(["rm", "-rf", d])
    os.makedirs(d)
    names = ["anchorage", "tonga-island", "tokangawha", "wharariki", "totaranui"]
    cmd = ["ffmpeg", "-y"]
    for n in names:
        cmd += ["-loop", "1", "-framerate", "25", "-t", "20", "-i", os.path.join(WALLS, n + ".jpg")]
    cmd += ["-f", "lavfi", "-t", "100", "-i", "anoisesrc=c=pink:a=0.004:r=48000", "-f", "lavfi", "-t", "100", "-i", "anullsrc=r=48000:cl=stereo"]
    # (PAL, 16:9: each photograph a little wider than the picture, moving slowly across it)
    part = "".join("[%d:v]scale=900:-2,crop=768:432:x='(iw-ow)*t/20':y=(ih-oh)/2,scale=720:576,setsar=64/45[v%d];" % (i, i) for i in range(5))
    cmd += ["-filter_complex", part + "".join("[v%d]" % i for i in range(5)) + "concat=n=5:v=1:a=0[v]", "-map", "[v]", "-map", "5:a", "-map", "6:a",
            "-target", "pal-dvd", "-aspect", "16:9", "-b:v", "3500k", "-threads", "3", os.path.join(d, "film.mpg")]
    run(cmd)
    with open(os.path.join(d, "dvd.xml"), "w") as f:
        f.write('<dvdauthor dest="%s/disc"><vmgm/><titleset><titles><video format="pal" aspect="16:9" widescreen="nopanscan"/><audio lang="en"/><audio lang="mi"/>'
                '<pgc><vob file="%s/film.mpg" chapters="0,0:20,0:40,1:00,1:20"/></pgc></titles></titleset></dvdauthor>' % (d, d))
    env = dict(os.environ, VIDEO_FORMAT="PAL")
    run(["dvdauthor", "-x", os.path.join(d, "dvd.xml")], env=env)
    run(["genisoimage", "-dvd-video", "-V", "TASMAN_SUMMER", "-o", image, os.path.join(d, "disc")])
    run(["rm", "-rf", d])
    print("a DVD: %s, %d MB" % (image, os.path.getsize(image) >> 20))


{"cd": cd, "dvd": dvd}[sys.argv[1]](sys.argv[2])
