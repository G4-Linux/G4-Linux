#!/usr/bin/env python3
"""A sample home for the launch page's screenshots, in the forge VM:

    python3 site/tasman/tools/sample-home.py HOME

Everything in it is made up: the people, their mail, their days and their notes. The
pictures are crops of Tasman's nine wallpapers (credited on the page), the album covers
and book covers are drawn here, and the songs, films and voice memos are quiet sound
and slow pans made with ffmpeg. Addresses use the reserved example domains. Nothing is
anyone's real data, and nothing bears another company's name or mark.
"""
import datetime as dt
import os
import pathlib
import random
import sqlite3
import subprocess
import sys
import zipfile

HOME = sys.argv[1]
REPO = str(next(p for p in pathlib.Path(__file__).resolve().parents if (p / ".git").exists()))      # (a copy of this folder in out/ finds it too)
# (the wallpapers from a private copy of the tree with patches not in it yet: G4SITE_SRC)
WALLS = os.environ.get("G4SITE_SRC", REPO) + "/branding/art/wallpapers/g4/large"
ORIG = REPO + "/out/wallpapers/tasman/originals"
ROOT = os.environ.get("G4SITE_ROOT", os.path.expanduser("~/work/site27/root"))
FONT = ROOT + "/usr/share/fonts/inter/Inter-SemiBold.ttf"
FONT_R = ROOT + "/usr/share/fonts/inter/Inter-Regular.ttf"
random.seed(27)
# The day it is in every picture: a Friday morning. (HOME/.day tells shots.sh, whose screen's clock starts there.)
NOW = dt.datetime(2026, 12, 18, 10, 30)
SHARE = os.path.join(HOME, ".local/share/g4linux")


def mk(*p):
    d = os.path.join(HOME, *p)
    os.makedirs(d, exist_ok=True)
    return d


def run(cmd, **kw):
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **kw)


def touch(path, when):
    t = when.timestamp()
    os.utime(path, (t, t))


def write(path, text, when=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(text)
    if when:
        touch(path, when)


# ---------------------------------------------------------------- folders

def folders():
    for d in ("Desktop", "Documents", "Downloads", "Pictures", "Music", "Videos", "Books", ".config/gtk-3.0"):
        mk(d)
    write(os.path.join(HOME, ".day"), NOW.strftime("%Y-%m-%d\n"))
    write(os.path.join(HOME, ".config/user-dirs.dirs"),
          'XDG_DESKTOP_DIR="$HOME/Desktop"\nXDG_DOCUMENTS_DIR="$HOME/Documents"\nXDG_DOWNLOAD_DIR="$HOME/Downloads"\n'
          'XDG_PICTURES_DIR="$HOME/Pictures"\nXDG_MUSIC_DIR="$HOME/Music"\nXDG_VIDEOS_DIR="$HOME/Videos"\n')
    docs = {
        "Tasman Itinerary.txt": ITINERARY,
        "Hut Bookings.txt": "Anchorage Hut: 2 bunks, Saturday 9 January\nAwaroa Hut: 2 bunks, Sunday 10 January\n",
        "Reading List.txt": "Southern Light\nThe Coast Track\nA Field Guide to Kea\nNotes from the Bach\n",
        "Speech for Nana's 80th.txt": "Kia ora koutou. Thank you all for coming...\n",
    }
    for i, (name, text) in enumerate(docs.items()):
        write(os.path.join(HOME, "Documents", name), text, NOW - dt.timedelta(days=i * 3 + 1))
    mk("Documents", "Receipts")
    mk("Documents", "Tramping")
    mk("Documents", "School")
    for i, name in enumerate(["Budget 2027.ods", "Bach Roster.ods", "Garden Plan.odt"]):
        write(os.path.join(HOME, "Documents", name), "sample\n", NOW - dt.timedelta(days=20 + i * 5))


ITINERARY = """Abel Tasman Coast Track: four days, south to north

Day 1  Mārahau to Anchorage Hut, 12.4 km
       Water taxi drops the packs at Anchorage. Lunch at Coquille Bay.
Day 2  Anchorage to Bark Bay, 8.4 km
       Cross Torrent Bay at low tide (check the tide table: 7:42 am).
Day 3  Bark Bay to Awaroa Hut, 13.5 km
       Onetahuti for a swim. Awaroa Inlet crossing two hours either side of low tide.
Day 4  Awaroa to Tōtaranui, 7.1 km
       Bus back to Mārahau at 3:30 pm.

Pack: sunscreen, sandflies' worst enemy, the good camera, two lunches each.
"""

# ---------------------------------------------------------------- pictures

PHOTOS = [
    # (wallpaper, crop as fractions x, y, w, h of the 4:3 large picture, name, days ago)
    ("aoraki-dusk", (0, 0, 1, 1), "Aoraki at sunset", 2),
    ("aoraki-dusk", (.35, .05, .45, .45), "Aoraki, the last light", 2),
    ("tasman-lake", (0, 0, 1, 1), "Tasman Lake", 3),
    ("tasman-lake", (.1, .3, .6, .6), "Icebergs", 3),
    ("tokangawha", (0, 0, 1, 1), "Tokangawhā", 9),
    ("tokangawha", (.25, .2, .5, .5), "Tokangawhā, close", 9),
    ("anchorage", (0, 0, 1, 1), "Anchorage from above", 10),
    ("anchorage", (.3, .25, .5, .5), "Anchorage Bay", 10),
    ("tonga-island", (0, 0, 1, 1), "Tonga Island", 11),
    ("tonga-island", (.4, .3, .45, .45), "Tonga Roadstead", 11),
    ("totaranui", (0, 0, 1, 1), "Tōtaranui", 12),
    ("totaranui", (0, .35, .55, .55), "Tōtaranui sand", 12),
    ("wharariki", (0, 0, 1, 1), "Wharariki Beach", 30),
    ("wharariki", (.45, .15, .5, .5), "Archway Islands", 30),
    ("kaiteriteri", (0, 0, 1, 1), "Dawn at Kaiteriteri", 41),
    ("kaiteriteri", (.2, .1, .55, .55), "Tasman Bay at dawn", 41),
    ("tasman-sea", (0, 0, 1, 1), "Sunset at Okuru", 60),
    ("tasman-sea", (.3, .2, .5, .5), "The Tasman Sea", 60),
    ("aoraki-dusk", (.05, .45, .5, .5), "The valley floor", 2),
    ("aoraki-dusk", (.55, .1, .4, .4), "The ridge", 2),
    ("tasman-lake", (.5, .05, .45, .45), "The glacier's face", 3),
    ("tokangawha", (0, .4, .5, .5), "Low tide", 9),
    ("anchorage", (0, .1, .55, .55), "Anchorage Hut's bay", 10),
    ("anchorage", (.45, .45, .5, .5), "Bush to the sea", 10),
    ("tonga-island", (0, .2, .5, .5), "Kayaks out", 11),
    ("totaranui", (.4, .1, .55, .55), "Tōtaranui headland", 12),
    ("wharariki", (0, .3, .5, .5), "Dunes", 30),
    ("wharariki", (.2, 0, .6, .6), "Wharariki at noon", 30),
    ("kaiteriteri", (.45, .35, .5, .5), "First light", 41),
    ("tasman-sea", (0, .3, .5, .5), "Driftwood", 60),
    ("tasman-sea", (.5, .4, .45, .45), "Mussel Point", 60),
    ("aoraki-dusk", (.2, .25, .6, .6), "Aoraki from the bridge", 1),
    ("tasman-lake", (.25, .45, .5, .5), "Meltwater", 3),
    ("tokangawha", (.55, .1, .4, .4), "Granite", 9),
]


def pictures():
    out = []
    for i, (wall, (x, y, w, h), title, ago) in enumerate(PHOTOS):
        src = os.path.join(WALLS, wall + ".jpg")
        dst = os.path.join(HOME, "Pictures", "IMG_%04d.jpg" % (4120 + i))
        W, H = 1680, 1260
        geo = "%dx%d+%d+%d" % (W * w, H * h, W * x, H * y)
        run(["convert", src, "-crop", geo, "+repage", "-resize", "1600x1200", "-quality", "88", dst])
        touch(dst, NOW - dt.timedelta(days=ago, hours=i % 5))
        out.append(dst)
    # A few on the Desktop and in Downloads, as people have them.
    run(["cp", os.path.join(HOME, "Pictures", "IMG_4120.jpg"), os.path.join(HOME, "Desktop", "Aoraki.jpg")])
    run(["cp", os.path.join(HOME, "Pictures", "IMG_4132.jpg"), os.path.join(HOME, "Downloads", "wharariki.jpg")])
    return out


# ---------------------------------------------------------------- music

ALBUMS = [
    ("Golden Bay", "The Mohua Quartet", "wharariki", "#f6efe2", 2025, ["Low Tide", "Archway", "Sandflies and Starlight", "Pūponga", "Farewell Spit", "The Long Walk Home", "Mohua", "Kahikatea"]),
    ("Southern Light", "Hana Morrison", "aoraki-dusk", "#fff4e8", 2026, ["Hooker Valley", "Alpenglow", "Mueller Hut", "Ice and Gold", "Sealy Tarns", "Aoraki"]),
    ("Evensong", "Aroha Chorus", "kaiteriteri", "#fdf3ea", 2024, ["Hine e Hine", "Pōkarekare Ana", "Evensong", "Tūī", "Kaiteriteri", "Te Aroha"]),
    ("Glacier", "Tasman Lake", "tasman-lake", "#e8f3f7", 2026, ["Moraine", "Terminal Face", "Calving", "Meltwater", "Blue Ice"]),
    ("Coast Track", "Sione Fifita", "anchorage", "#effaf6", 2025, ["Mārahau", "Coquille Bay", "Torrent Bay", "Bark Bay", "Onetahuti", "Awaroa", "Tōtaranui"]),
    ("Split", "The Kererū", "tokangawha", "#f0f7fb", 2023, ["Split", "Granite", "Tide Turning", "Two Halves", "Rock Pool"]),
    ("West Coast Sunsets", "Callan Merrowby", "tasman-sea", "#fff0e6", 2026, ["Okuru", "Haast", "Driftwood", "Westerly", "Mussel Point", "Last Light"]),
    ("Roadstead", "Mere Kingi Trio", "tonga-island", "#eef7f5", 2024, ["Tonga Island", "Seal Colony", "Kayaks", "Roadstead", "Onetahuti Blues"]),
    ("Tōtaranui", "Nalini Thistlewood", "totaranui", "#fbf6ec", 2025, ["Morning", "Campground", "Gibbs Hill", "Anapai", "Evening"]),
]


def cover(path, wall, title, artist, ink):
    """An album cover: a square of the photograph, the title and artist set in Inter."""
    src = os.path.join(WALLS, wall + ".jpg")
    run(["convert", src, "-gravity", "center", "-crop", "1260x1260+0+0", "+repage", "-resize", "600x600",
         "-fill", "#00000033", "-draw", "rectangle 0 440 600 600",
         "-font", FONT, "-pointsize", "44", "-fill", ink, "-gravity", "southwest", "-annotate", "+34+74", title,
         "-font", FONT_R, "-pointsize", "26", "-annotate", "+36+36", artist,
         "-quality", "90", path])


# (An album with music in it, for the visualiser to move to: ours, from sums alone, by the visualiser's own tests.)
HEARD = {"Golden Bay": ["slow", "waltz", "dance", "slow", "waltz", "dance", "slow", "waltz"]}


def tunes():
    d = os.path.join(os.path.dirname(HOME.rstrip("/")), "tunes")
    if not os.path.exists(os.path.join(d, "waltz.wav")):
        src = os.environ.get("G4SITE_SRC", REPO) + "/apps/music/visual/test/songs.py"
        run([sys.executable, src, d])
    return d


def music():
    for a, (album, artist, wall, ink, year, songs) in enumerate(ALBUMS):
        d = mk("Music", artist, album)
        cover(os.path.join(d, "cover.jpg"), wall, album, artist, ink)
        for n, song in enumerate(songs, 1):
            secs = random.randint(150, 330)
            path = os.path.join(d, "%02d %s.mp3" % (n, song))
            # Quiet sound at a low rate: the songs' lengths are real, and they take little room.
            sound = ["-f", "lavfi", "-i", "anoisesrc=d=%d:c=pink:a=0.004:r=22050" % secs, "-ac", "1", "-b:a", "16k"]
            if album in HEARD:
                sound = ["-stream_loop", "-1", "-i", "%s/%s.wav" % (tunes(), HEARD[album][n - 1]), "-t", str(secs), "-b:a", "96k"]
            run(["ffmpeg", "-y"] + sound + ["-metadata", "title=" + song, "-metadata", "artist=" + artist,
                 "-metadata", "album_artist=" + artist, "-metadata", "album=" + album,
                 "-metadata", "track=%d/%d" % (n, len(songs)), "-metadata", "date=%d" % year,
                 "-metadata", "genre=" + ["Folk", "Classical", "Choral", "Ambient", "Jazz"][a % 5], path])
            touch(path, NOW - dt.timedelta(days=a * 13 + n))


# ---------------------------------------------------------------- videos

FILMS = [
    ("Abel Tasman Coast Track", "anchorage", 1500), ("Aoraki at Dusk", "aoraki-dusk", 840),
    ("Golden Bay Summer", "wharariki", 2280), ("Kayaking the Roadstead", "tonga-island", 1260),
    ("The Tasman Glacier", "tasman-lake", 1920), ("West Coast Road Trip", "tasman-sea", 3120),
]


def videos():
    for i, (title, wall, secs) in enumerate(FILMS):
        path = os.path.join(HOME, "Videos", title + ".mp4")
        # A slow pan across the photograph, then a still frame for the film's length.
        run(["ffmpeg", "-y", "-framerate", "1", "-loop", "1", "-i", os.path.join(WALLS, wall + ".jpg"),
             "-f", "lavfi", "-i", "anullsrc=r=22050:cl=mono", "-t", str(secs),
             "-vf", "scale=640:480,format=yuv420p", "-r", "1", "-c:v", "libx264", "-preset", "veryfast",
             "-tune", "stillimage", "-crf", "30", "-c:a", "aac", "-b:a", "8k", "-shortest",
             "-metadata", "title=" + title, path])
        touch(path, NOW - dt.timedelta(days=i * 9 + 2))


# ---------------------------------------------------------------- books

BOOKS = [
    ("The Coast Track", "Mere Kingi", "anchorage", "#ffffff"),
    ("Southern Light", "Jonah Whitterby", "aoraki-dusk", "#fff6ea"),
    ("A Field Guide to Kea", "Hana Morrison", "tasman-lake", "#ffffff"),
    ("Notes from the Bach", "Tobin Larkmere", "kaiteriteri", "#ffffff"),
    ("The Archway", "Nalini Thistlewood", "wharariki", "#ffffff"),
    ("Westerly", "Callan Merrowby", "tasman-sea", "#ffffff"),
]

CHAPTER = [
    "The water taxi left us at Anchorage just after nine, with the tide on its way out and the sand still cool. "
    "Behind the beach the bush rose steeply, kānuka and beech, and somewhere in it a tūī was working through "
    "every song it knew.",
    "We had four days and no particular hurry. Mere had the map, folded to the first day's walk, and the tide "
    "table written on the back of her hand in biro. Torrent Bay could be crossed for two hours either side of "
    "low water; after that it was the long way round, an hour more, over the hill.",
    "By noon the haze had burned off and the whole of Tasman Bay lay open below the track: Adele Island, the "
    "Fisherman, and far off, the blue line of the ranges above Nelson. We ate lunch on a rock above Te Pukatea, "
    "and nobody said much at all.",
    "It is a strange thing, to walk somewhere so beautiful that talk feels like an interruption. The track does "
    "the talking. The sea does the rest.",
]


def book(path, title, author, wall, ink):
    tmp = path + ".cover.jpg"
    run(["convert", os.path.join(WALLS, wall + ".jpg"), "-gravity", "center", "-crop", "945x1260+0+0", "+repage",
         "-resize", "600x800", "-fill", "#0000004d", "-draw", "rectangle 0 0 600 230",
         "-font", FONT, "-pointsize", "52", "-fill", ink, "-gravity", "north", "-annotate", "+0+70", title,
         "-font", FONT_R, "-pointsize", "28", "-annotate", "+0+150", author, "-quality", "86", tmp])
    uid = "urn:uuid:g4linux-sample-%s" % abs(hash(title))
    chapters = "".join("<p>%s</p>\n" % p for p in CHAPTER)
    with zipfile.ZipFile(path, "w") as z:
        z.writestr(zipfile.ZipInfo("mimetype"), "application/epub+zip")
        z.writestr("META-INF/container.xml",
                   '<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">'
                   '<rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>')
        z.writestr("OEBPS/content.opf", f'''<?xml version="1.0" encoding="UTF-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id">
<metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="id">{uid}</dc:identifier>
<dc:title>{title}</dc:title><dc:creator>{author}</dc:creator><dc:language>en-NZ</dc:language>
<meta property="dcterms:modified">2026-12-01T00:00:00Z</meta><meta name="cover" content="cover"/></metadata>
<manifest><item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>
<item id="cover" href="cover.jpg" media-type="image/jpeg" properties="cover-image"/>
<item id="c1" href="c1.xhtml" media-type="application/xhtml+xml"/><item id="c2" href="c2.xhtml" media-type="application/xhtml+xml"/></manifest>
<spine><itemref idref="c1"/><itemref idref="c2"/></spine></package>''')
        z.writestr("OEBPS/nav.xhtml", '<?xml version="1.0" encoding="UTF-8"?><html xmlns="http://www.w3.org/1999/xhtml" '
                   'xmlns:epub="http://www.idpf.org/2007/ops"><head><title>Contents</title></head><body><nav epub:type="toc">'
                   '<ol><li><a href="c1.xhtml">One: Anchorage</a></li><li><a href="c2.xhtml">Two: Bark Bay</a></li></ol></nav></body></html>')
        for n, name in ((1, "One: Anchorage"), (2, "Two: Bark Bay")):
            z.writestr("OEBPS/c%d.xhtml" % n, '<?xml version="1.0" encoding="UTF-8"?><html xmlns="http://www.w3.org/1999/xhtml">'
                       '<head><title>%s</title></head><body><h1>%s</h1>\n%s</body></html>' % (name, name, chapters))
        z.write(tmp, "OEBPS/cover.jpg")
    os.remove(tmp)


def books():
    for i, (title, author, wall, ink) in enumerate(BOOKS):
        path = os.path.join(HOME, "Books", title + ".epub")
        book(path, title, author, wall, ink)
        touch(path, NOW - dt.timedelta(days=i * 6 + 1))


# ---------------------------------------------------------------- voice memos

MEMOS = [("Bellbirds at Tōtaranui", 94, 5), ("Ideas for the talk", 212, 1), ("Nana's pavlova, as she told it", 386, 12),
         ("Kayak hire: what to ask", 47, 20)]


def memos():
    d = mk("Music", "Voice Memos")
    for i, (name, secs, ago) in enumerate(MEMOS):
        path = os.path.join(d, name + ".ogg")
        # Something with a voice's rise and fall, so the waveform looks like speech.
        expr = "0.35*sin(2*PI*180*t)*abs(sin(2*PI*1.7*t))*abs(sin(2*PI*0.23*t+%d))*(0.6+0.4*sin(2*PI*5.1*t))" % i
        run(["ffmpeg", "-y", "-f", "lavfi", "-i", "aevalsrc='%s':s=48000:d=%d" % (expr, secs),
             "-af", "highpass=f=90,lowpass=f=3400", "-ac", "1", "-c:a", "libopus", "-b:a", "24k",
             "-metadata", "title=" + name, path])
        touch(path, NOW - dt.timedelta(days=ago, hours=i * 3))


# ---------------------------------------------------------------- notes, stickies

NOTES = [
    ("Abel Tasman packing list", 1, [("title", "Abel Tasman packing list"), ("check1", "Tide table"), ("check1", "Sunscreen and hats"),
        ("check", "Sandfly repellent"), ("check", "Two lunches each"), ("check", "The good camera"), ("check", "Water taxi tickets"),
        ("body", ""), ("heading", "Huts"), ("bullet", "Anchorage: Saturday 9 January"), ("bullet", "Awaroa: Sunday 10 January")]),
    ("Pavlova, Nana's way", 3, [("title", "Pavlova, Nana's way"), ("body", "Six egg whites, a cup and a half of caster sugar, a teaspoon of vinegar and one of cornflour."),
        ("number", "Beat the whites until stiff."), ("number", "Add the sugar a spoonful at a time."), ("number", "Fold in the vinegar and cornflour."),
        ("number", "An hour at 120°, then leave it in the oven to cool.")]),
    ("Ideas for the bach", 6, [("title", "Ideas for the bach"), ("bullet", "Paint the deck before Christmas"), ("bullet", "New shelf for the books"),
        ("bullet", "Fix the gate"), ("bullet", "Plant a pōhutukawa by the drive")]),
    ("Book club, January", 9, [("title", "Book club, January"), ("body", "Southern Light, by Jonah Whitterby. At Nalini's, the 14th, 7 pm.")]),
    ("Things to show Nana on the PowerBook", 14, [("title", "Things to show Nana on the PowerBook"), ("check1", "Photos of the trip"),
        ("check", "Voice memo of the bellbirds"), ("check", "How to make the writing bigger")]),
]


def esc(t):
    return t.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def notes():
    d = os.path.join(SHARE, "notes")
    os.makedirs(d, exist_ok=True)
    path = os.path.join(d, "notes.db")
    if os.path.exists(path):
        os.remove(path)
    db = sqlite3.connect(path)
    db.executescript(
        "CREATE TABLE folders (id INTEGER PRIMARY KEY, name TEXT NOT NULL, created INTEGER NOT NULL);"
        "CREATE TABLE notes (id INTEGER PRIMARY KEY, folder INTEGER NOT NULL, title TEXT NOT NULL DEFAULT '',"
        " snippet TEXT NOT NULL DEFAULT '', plain TEXT NOT NULL DEFAULT '', body TEXT NOT NULL DEFAULT '', picture TEXT,"
        " pinned INTEGER NOT NULL DEFAULT 0, created INTEGER NOT NULL, modified INTEGER NOT NULL, deleted INTEGER NOT NULL DEFAULT 0);"
        "CREATE TABLE pictures (note INTEGER NOT NULL, name TEXT NOT NULL);"
        "CREATE INDEX notes_folder ON notes(folder, deleted);CREATE INDEX pictures_note ON pictures(note);"
        "PRAGMA user_version = 1;")
    t0 = int(NOW.timestamp())
    db.execute("INSERT INTO folders VALUES (1, 'Notes', ?)", (t0 - 86400 * 90,))
    for title, ago, lines in NOTES:
        body, plain = [], []
        for style, text in lines:
            attrs = {"title": ' s="title"', "heading": ' s="heading"', "body": "", "bullet": ' s="bullet"',
                     "number": ' s="number"', "check": ' s="check"', "check1": ' s="check" d="1"'}[style]
            body.append("<p%s>%s</p>" % (attrs, esc(text)))
            plain.append(text)
        snippet = next((t for s, t in lines[1:] if t), "")
        when = t0 - ago * 86400
        db.execute("INSERT INTO notes (folder, title, snippet, plain, body, created, modified) VALUES (1, ?, ?, ?, ?, ?, ?)",
                   (title, snippet, "\n".join(plain), "<note>%s</note>" % "".join(body), when - 3600, when))
    db.commit()
    db.close()


def stickies():
    # (In the screen's logical pixels: a 1024 x 768 desktop, whatever its scale.)
    notes = [("Yellow", 560, 90, 210, 160, "Feijoas, milk, bread\nPick up the film from Tobin"),
             ("Blue", 600, 290, 220, 140, "Ring Mere about Saturday's kayak"),
             ("Green", 800, 150, 190, 150, "Back up the photos\nbefore the trip!")]
    out = []
    for i, (colour, x, y, w, h, text) in enumerate(notes):
        out.append("[note-%d]\ncolour=%s\nx=%d\ny=%d\nwidth=%d\nheight=%d\nsize=13\nfolded=false\nfloating=false\n"
                   "see-through=false\ntext=%s\n" % (i + 1, colour, x, y, w, h, text.replace("\n", "\\n")))
    write(os.path.join(SHARE, "stickies", "stickies.ini"), "\n".join(out))


# ---------------------------------------------------------------- calendars, reminders, contacts

def utc(t):
    return (t - dt.timedelta(hours=13)).strftime("%Y%m%dT%H%M%SZ")   # NZDT is UTC+13 in December


def cal_folder(folder, name, colour, items):
    d = os.path.join(SHARE, folder)
    os.makedirs(d, exist_ok=True)
    write(os.path.join(d, "displayname"), name + "\n")
    write(os.path.join(d, "color"), colour + "\n")
    for uid, text in items:
        write(os.path.join(d, uid + ".ics"),
              "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//G4 Linux//Sample//EN\r\n" + text + "END:VCALENDAR\r\n")


def ev(uid, title, day, h1, m1, h2, m2, place=""):
    s = dt.datetime(2026, 12, day, h1, m1)
    e = dt.datetime(2026, 12, day, h2, m2)
    return uid, ("BEGIN:VEVENT\r\nUID:%s\r\nDTSTAMP:20261201T000000Z\r\nDTSTART:%s\r\nDTEND:%s\r\nSUMMARY:%s\r\n%s"
                 "END:VEVENT\r\n" % (uid, utc(s), utc(e), title, "LOCATION:%s\r\n" % place if place else ""))


def allday(uid, title, d1, d2):
    return uid, ("BEGIN:VEVENT\r\nUID:%s\r\nDTSTAMP:20261201T000000Z\r\nDTSTART;VALUE=DATE:202612%02d\r\n"
                 "DTEND;VALUE=DATE:202612%02d\r\nSUMMARY:%s\r\nEND:VEVENT\r\n" % (uid, d1, d2, title))


def calendars():
    cal_folder("calendars/local-home", "Home", "#1badf8", [
        ev("h1", "Swim at Freyberg", 14, 7, 0, 8, 0), ev("h2", "Swim at Freyberg", 16, 7, 0, 8, 0),
        ev("h3", "Swim at Freyberg", 18, 7, 0, 8, 0), ev("h4", "Choir", 15, 19, 0, 21, 0, "St Andrew's hall"),
        ev("h5", "Dinner with Nalini and Tobin", 17, 18, 30, 21, 0), ev("h6", "Farmers' market", 19, 8, 30, 10, 0),
        ev("h7", "Christmas shopping", 19, 13, 0, 15, 30), allday("h8", "Mere's birthday", 20, 21),
        ev("h9", "Pack for the bach", 20, 14, 0, 16, 0)])
    cal_folder("calendars/local-work", "Work", "#cc73e1", [
        ev("w1", "Team stand-up", 14, 9, 0, 9, 30), ev("w2", "Team stand-up", 15, 9, 0, 9, 30),
        ev("w3", "Team stand-up", 16, 9, 0, 9, 30), ev("w4", "Team stand-up", 17, 9, 0, 9, 30),
        ev("w5", "Design review", 15, 11, 0, 12, 30, "Kōwhai room"), ev("w6", "Lunch with Sione", 16, 12, 30, 13, 30),
        ev("w7", "Planning for 2027", 17, 14, 0, 16, 0, "Rimu room"), ev("w8", "Office break-up", 18, 16, 0, 19, 0)])
    cal_folder("calendars/local-family", "Family", "#63da38", [
        ev("f1", "Nana's doctor", 16, 10, 0, 11, 0), ev("f2", "School prizegiving", 14, 18, 0, 19, 30, "School hall"),
        ev("f3", "Call Mum", 18, 19, 30, 20, 0)])

    def todo(uid, title, due=None, done=False, note=""):
        lines = ["BEGIN:VTODO", "UID:" + uid, "DTSTAMP:20261201T000000Z", "SUMMARY:" + title]
        if due:
            lines.append("DUE;VALUE=DATE:" + due)
        if note:
            lines.append("DESCRIPTION:" + note)
        lines.append("STATUS:COMPLETED" if done else "STATUS:NEEDS-ACTION")
        if done:
            lines.append("COMPLETED:20261217T020000Z")
        lines.append("END:VTODO")
        return uid, "\r\n".join(lines) + "\r\n"
    cal_folder("reminders/list-reminders", "Reminders", "#ff9500", [
        todo("r1", "Renew the car's registration", "20261218"), todo("r2", "Post Christmas cards", "20261219"),
        todo("r3", "Book the water taxi", "20261221", note="Mārahau to Anchorage, two people, two packs"),
        todo("r4", "Return library books", "20261222"), todo("r5", "Water the tomatoes", done=True)])
    cal_folder("reminders/list-tramping", "Tramping", "#34c759", [
        todo("t1", "Check the tide table for Awaroa"), todo("t2", "Buy hut tickets"), todo("t3", "New boot laces", done=True)])
    cal_folder("reminders/list-home", "Home", "#007aff", [
        todo("m1", "Clean the gutters"), todo("m2", "Fix the gate"), todo("m3", "Paint the deck", "20261223")])


PEOPLE = [
    ("Aroha", "Tane", "aroha.tane@example.com", "021 555 0142", "Wellington", "1990-03-14", "Kōwhai Design"),
    ("Hana", "Morrison", "hana@example.org", "027 555 0178", "Nelson", "1987-07-02", ""),
    ("Jonah", "Whitterby", "jonah.w@example.net", "022 555 0119", "Christchurch", "", "Southern Press"),
    ("Callan", "Merrowby", "callan.merrowby@example.com", "021 555 0163", "Hokitika", "1993-11-21", ""),
    ("Mere", "Kingi", "mere.kingi@example.org", "027 555 0107", "Motueka", "1985-12-20", "Mere Kingi Trio"),
    ("Nalini", "Thistlewood", "nalini@example.com", "022 555 0184", "Wellington", "1991-05-30", "Rimu Software"),
    ("Sione", "Fifita", "sione.f@example.net", "021 555 0126", "Auckland", "", "Coast Track Kayaks"),
    ("Tobin", "Larkmere", "tobin.larkmere@example.com", "027 555 0151", "Tākaka", "1979-09-09", ""),
]


def contacts():
    d = os.path.join(SHARE, "contacts", "personal")
    os.makedirs(d, exist_ok=True)
    write(os.path.join(d, "displayname"), "Contacts\n")
    for i, (first, last, email, phone, city, bday, org) in enumerate(PEOPLE):
        lines = ["BEGIN:VCARD", "VERSION:3.0", "UID:sample-%d" % i, "N:%s;%s;;;" % (last, first), "FN:%s %s" % (first, last),
                 "EMAIL;TYPE=home:" + email, "TEL;TYPE=cell:" + phone, "ADR;TYPE=home:;;;%s;;;New Zealand" % city]
        if org:
            lines.append("ORG:" + org)
        if bday:
            lines.append("BDAY:" + bday)
        lines.append("END:VCARD")
        write(os.path.join(d, "%s-%s.vcf" % (first.lower(), last.lower())), "\r\n".join(lines) + "\r\n")


ARTICLE = """<!doctype html><html lang="en-NZ"><head><meta charset="utf-8"><title>Four days on the Coast Track</title>
<meta property="og:title" content="Four days on the Coast Track"><meta name="author" content="Mere Kingi"></head>
<body><header><nav>Home · Tramping · Kayaking · Huts · Subscribe · Sign in</nav><div class="banner">Advertisement</div></header>
<main><article><h1>Four days on the Coast Track</h1><p class="byline">By Mere Kingi · 12 December 2026</p>
%s<h2>When to go</h2><p>Late summer is kindest: the water is at its warmest, the school holidays are over, and the huts have room again.
Book early all the same, and carry the tide table everywhere.</p></article>
<aside><h3>Related</h3><ul><li>Ten huts for families</li><li>What to pack for the Heaphy</li></ul></aside>
<section class="comments"><h3>Comments (24)</h3><p>Great read!</p></section></main>
<footer>Sign up for our newsletter · Privacy · Terms</footer></body></html>
"""


# ---------------------------------------------------------------- a small program of Aroha's, for Lathe

TIDE = {
    "tide.c": """/* When is Awaroa Inlet low enough to cross?
 * Two hours either side of low water, and not a minute more. */
#include <math.h>
#include "tide.h"

#define LUNAR_DAY 24.84          /* hours, from one moonrise to the next */

static const double mean = 2.25; /* metres of water, half way */
static const double swing = 1.65;

/* How deep it is, HOURS after low water. */
double tide_height(double hours)
{
	double turn = 2 * M_PI * hours / (LUNAR_DAY / 2);
	return mean - swing * cos(turn);
}

/* The next low water after NOW, from one we know. */
double tide_next_low(double known, double now)
{
	while (known < now)
		known += LUNAR_DAY / 2;
	return known;
}

int tide_can_cross(double low, double now)
{
	return fabs(now - low) <= 2.0;
}
""",
    "tide.h": """#ifndef TIDE_H
#define TIDE_H

double tide_height(double hours);
double tide_next_low(double known, double now);
int tide_can_cross(double low, double now);

#endif
""",
    "main.c": """#include <stdio.h>
#include "tide.h"

#define KNOWN_LOW 7.70           /* 7:42 am, from the tide table */

static void line(const char *what, double at)
{
	int h = (int)at % 24, m = (int)((at - (int)at) * 60 + .5);
	printf("%-12s %2d:%02d %s   %.1f m\\n", what, h % 12 ? h % 12 : 12, m,
	       h < 12 ? "am" : "pm", tide_height(at - KNOWN_LOW));
}

int main(void)
{
	double low = KNOWN_LOW, next = tide_next_low(low, low + 1);

	puts("Awaroa Inlet, today");
	line("Low water", low);
	line("High water", (low + next) / 2);
	line("Low water", next);
	puts("Cross two hours either side of low water.");
	return 0;
}
""",
    "Makefile": """CFLAGS ?= -O2 -Wall

tide: main.o tide.o
	$(CC) -o $@ $^ -lm

main.o tide.o: tide.h

run: tide
	./tide

clean:
	rm -f tide *.o
""",
    "README.md": """# Tide Clock

When can we cross **Awaroa Inlet**? It prints the day's low and high water, and the hours
either side when the crossing is safe.

- `make run` to see today's
- Heights are a guide: always carry the tide table
""",
    "tests/check.sh": """#!/bin/sh
# Low water is low, and high water isn't.
set -e
./tide | grep -q 'Low water .* 0.6 m'
./tide | grep -q 'High water .* 3.9 m'
echo "Two checks passed."
""",
}


def lathe():
    d = mk("Documents", "Tide Clock")
    env = dict(os.environ, HOME=HOME, GIT_CONFIG_GLOBAL=os.path.join(HOME, ".gitconfig"))
    write(os.path.join(HOME, ".gitconfig"), "[user]\n\tname = Aroha Tane\n\temail = aroha.tane@example.com\n[init]\n\tdefaultBranch = main\n")
    subprocess.run(["rm", "-rf", os.path.join(d, ".git")], check=True)

    def git(*args, ago=0):
        when = (NOW - dt.timedelta(days=ago)).strftime("%Y-%m-%dT%H:%M:%S+1300")
        run(["git", "-C", d] + list(args), env=dict(env, GIT_AUTHOR_DATE=when, GIT_COMMITTER_DATE=when))
    for name, text in TIDE.items():
        # (first as it was committed: no crossing worked out yet, so that the last change is there to see)
        if name == "tide.c":
            text = text[:text.index("\nint tide_can_cross")]
        if name == "tide.h":
            text = text.replace("int tide_can_cross(double low, double now);\n", "")
        write(os.path.join(d, name), text)
    os.chmod(os.path.join(d, "tests/check.sh"), 0o755)
    write(os.path.join(d, ".gitignore"), "tide\n*.o\n")
    git("init", "-q")
    git("add", ".", ago=6)
    git("commit", "-q", "-m", "Low and high water, from one tide we know", ago=6)
    for name in ("tide.c", "tide.h"):
        write(os.path.join(d, name), TIDE[name], NOW - dt.timedelta(minutes=50))
    for name in TIDE:
        if name not in ("tide.c", "tide.h"):
            touch(os.path.join(d, name), NOW - dt.timedelta(days=6))


def settle():
    """Folders as old as the newest thing in them (they were all made just now), and nothing from the future."""
    for r_, dirs, files in os.walk(HOME, topdown=False):
        ts = [os.lstat(os.path.join(r_, n)).st_mtime for n in dirs + files]
        t = min(max(ts), NOW.timestamp()) if ts else (NOW - dt.timedelta(days=8)).timestamp()
        for n in files:
            f = os.path.join(r_, n)
            if not os.path.islink(f) and os.lstat(f).st_mtime > NOW.timestamp():
                os.utime(f, (t, t) if t < NOW.timestamp() else (NOW.timestamp() - 3600,) * 2)
        if r_ != HOME and ".git" not in r_:
            os.utime(r_, (t, t))


def extras():
    # The Terminal's prompt and title: a made-up person on a made-up Mac called g4.
    write(os.path.join(HOME, ".bashrc"), "PS1='aroha@g4:\\w\\$ '\nPROMPT_COMMAND='printf \"\\033]0;aroha@g4: ~\\007\"'\n"
          "export LS_COLORS='di=1;34'\nalias ls='ls --color=auto'\n")
    # What a Help session under way has found and run (shoot-extra.sh help makes the rest of it, for the picture).
    d = os.path.join(HOME, ".help-state")
    write(os.path.join(d, "notes"), "found\tThe brightness keys did nothing: the graphics driver had no control for this backlight.\n"
          "fixed\tThe brightness keys work now (F1 and F2). Try them!\n"
          "info\tRestarting the Mac in a minute to try a new kernel. The session carries on afterwards.\n")
    write(os.path.join(d, "log"), "ran\tuname -a; cat /proc/cpuinfo\ndone\t0\t412\nran\tdmesg | grep -i backlight\ndone\t0\t903\n"
          "ran\tcat /sys/class/backlight/*/max_brightness\ndone\t0\t120\nran\tdmesg --level=err,warn | tail -40\n")
    # (Mail's account, on this site's own test server: mail-sample.sh home)
    # A web page with the usual around it, for the Browser's Reader.
    # (Not in Documents: its file icon would show another browser's mark in the Dock's stack.)
    write(os.path.join(HOME, ".web", "coast-track.html"), ARTICLE % "".join("<p>%s</p>" % p for p in CHAPTER))


if __name__ == "__main__":
    steps = sys.argv[2:] or ["folders", "pictures", "music", "videos", "books", "memos", "notes", "stickies", "calendars", "contacts",
                             "lathe", "extras", "settle"]
    for s in steps:
        globals()[s]()
        print("sample-home: %s" % s)
