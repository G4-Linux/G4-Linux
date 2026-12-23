#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Made-up podcasts for the launch page's screenshots: six shows' feeds, covers from Tasman's own photographs
(credited on the page), one quiet recording, and the list that brings them all into Podcasts (OPML).

    sample-podcasts.py DIR PORT        writes DIR; serve it at http://127.0.0.1:PORT/ (podcast-sample.sh)

Every show, person and episode is made up. The day is the sample home's (sample-home.py NOW)."""
import datetime as dt
import os
import pathlib
import subprocess
import sys
from xml.sax.saxutils import escape

DIR, PORT = sys.argv[1], sys.argv[2]
REPO = str(next(p for p in pathlib.Path(__file__).resolve().parents if (p / ".git").exists()))      # (a copy of this folder in out/ finds it too)
WALLS = os.environ.get("G4SITE_SRC", REPO) + "/branding/art/wallpapers/g4/large"
FONT = os.environ.get("G4SITE_ROOT", os.path.expanduser("~/work/site27/root")) + "/usr/share/fonts/inter/Inter-Bold.ttf"
if not os.path.exists(FONT):
    FONT = FONT.replace("Inter-Bold", "Inter-SemiBold")
NOW = dt.datetime(2026, 12, 18, 10, 30, tzinfo=dt.timezone(dt.timedelta(hours=13)))
AT = "http://127.0.0.1:%s/" % PORT

SHOWS = [
    # (file, title in two lines, who, about, photograph, ink, the shade under the words, episodes, newest first)
    ("tides", "Between\nthe Tides", "Golden Bay Sound Works", "Walks, weather and the people of the coast.", "wharariki", "#ffffff", "#00000044",
     ["The Low-Tide Crossing", "Keepers of the Hut Book", "What the Oystercatcher Knows", "A Night at Bark Bay", "Reading the Swell", "The Last Water Taxi", "Sand"]),
    ("slow", "Slow\nComputers", "Rimu Workshop", "Old machines, new life, and the pleasure of doing one thing at a time.", "tasman-lake", "#ffffff", "#00000055",
     ["A Laptop for Life", "The Joy of One Window", "Mending the Hinge", "Letters from a Beige Tower", "Why We Still Love Discs", "Quiet Fans"]),
    ("pot", "One\nGood Pot", "Hana and Mere", "Supper from whatever is in the garden.", "totaranui", "#ffffff", "#00000044",
     ["Feijoa Season", "Bread Without Fuss", "Soup for a Southerly", "Nana's Pavlova", "Beans, Properly", "Picnic Food"]),
    ("sky", "Dark Sky\nDiary", "Tekapo Night Club", "What to look for overhead this week.", "kaiteriteri", "#ffffff", "#00000055",
     ["The Pot and the Belt", "A Comet, Perhaps", "Satellites at Supper", "How to See in the Dark", "The Moon by Binocular"]),
    ("hill", "The Long\nWay Up", "Callan Merrowby", "Slow journeys in the hills, on foot.", "aoraki-dusk", "#ffffff", "#00000044",
     ["Snow Line", "Two Days of Rain", "The Swing Bridge", "A Borrowed Tent", "Over the Saddle", "Tea at the Top"]),
    ("still", "Still\nWater", "Nalini Thistlewood", "Ten minutes of calm by the sea.", "anchorage", "#ffffff", "#00000044",
     ["Early Light", "Rain on the Jetty", "Skimming Stones", "Fog Lifting", "Evening"]),
]
NOTES = {
    "The Low-Tide Crossing": "<p>Mere walks Awaroa Inlet with the hut warden, two hours either side of low water, and learns why nobody hurries.</p>"
                             "<p><b>In this episode</b></p><ul><li>Reading a tide table</li><li>What to carry across</li><li>The warden's favourite hour</li></ul>",
}


def run(cmd):
    subprocess.run(cmd, check=True, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


os.makedirs(DIR, exist_ok=True)
# Forty minutes of nearly nothing: one minute, forty times over (a constant bit rate, so a player reckons its length right).
run(["ffmpeg", "-y", "-f", "lavfi", "-i", "anoisesrc=d=60:c=pink:a=0.004:r=22050", "-ac", "1", "-b:a", "16k", "-write_xing", "0",
     "-id3v2_version", "0", os.path.join(DIR, "minute.mp3")])
with open(os.path.join(DIR, "minute.mp3"), "rb") as one, open(os.path.join(DIR, "episode.mp3"), "wb") as all_of_it:
    all_of_it.write(one.read() * 40)
os.unlink(os.path.join(DIR, "minute.mp3"))
size = os.path.getsize(os.path.join(DIR, "episode.mp3"))
opml = []
for n, (key, title, who, about, wall, ink, shade, episodes) in enumerate(SHOWS):
    run(["convert", os.path.join(WALLS, wall + ".jpg"), "-gravity", "center", "-crop", "1260x1260+0+0", "+repage", "-resize", "600x600",
         "-fill", shade, "-draw", "rectangle 0,0 600,600", "-font", FONT, "-pointsize", "92", "-interline-spacing", "-14", "-fill", ink,
         "-gravity", "southwest", "-annotate", "+38+36", title, "-quality", "90", os.path.join(DIR, key + ".jpg")])
    name = title.replace("\n", " ")
    items = ""
    for i, e in enumerate(episodes):
        when = NOW - dt.timedelta(days=i * 7 + n * 1.25, hours=n * 3 + 1.5)
        secs = (24 + (n * 7 + i * 11) % 31) * 60 + 17
        notes = NOTES.get(e, "<p>%s This week: %s.</p><p>Recorded by %s. Thank you for listening.</p>" % (about, e.lower(), who))
        items += ("<item><title>%s</title><guid>%s-%d</guid><pubDate>%s</pubDate><itunes:duration>%d</itunes:duration>"
                  '<enclosure url="%sepisode.mp3?%s%d" type="audio/mpeg" length="%d"/><description>%s</description></item>'
                  % (escape(e), key, i, when.strftime("%a, %d %b %Y %H:%M:%S %z"), secs, AT, key, i, size, escape(notes)))
    with open(os.path.join(DIR, key + ".xml"), "w", encoding="utf-8") as f:
        f.write('<?xml version="1.0" encoding="UTF-8"?><rss version="2.0" xmlns:itunes="http://www.itunes.com/dtds/podcast-1.0.dtd"><channel>'
                '<title>%s</title><itunes:author>%s</itunes:author><description>%s</description><itunes:image href="%s%s.jpg"/>%s</channel></rss>'
                % (escape(name), escape(who), escape(about), AT, key, items))
    opml.append('<outline type="rss" text="%s" xmlUrl="%s%s.xml"/>' % (escape(name), AT, key))
with open(os.path.join(DIR, "shows.opml"), "w", encoding="utf-8") as f:
    f.write('<opml version="1.0"><body>%s</body></opml>' % "".join(opml))
print("podcasts: %d shows in %s" % (len(SHOWS), DIR))
