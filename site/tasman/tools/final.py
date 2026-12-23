#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Every picture of the launch page, in one go, from a finished disc. On the Mac:

    python3 site/tasman/tools/final.py [REV]              all of them; the last line is "PICTURES DONE" or "FAILED: why"
    python3 site/tasman/tools/final.py [REV] --check      is everything there for it? Some ten seconds; no pictures
    python3 site/tasman/tools/final.py [REV] --only NAME,NAME    some again, by their names here or on the page
    python3 site/tasman/tools/final.py [REV] --go-on      after a run that stopped or failed: what it took that's right stays
    python3 site/tasman/tools/final.py [REV] --finish     take up a run that this end lost sight of
    python3 site/tasman/tools/final.py [REV] --stop       end one
    python3 site/tasman/tools/final.py --list             the pictures: which program, its window, what's in it
    python3 site/tasman/tools/final.py --clean            give back the room it keeps in the build VM (about 600 MB)

REV is a disc's: out/g4linux-public-REV.iso, and out/disc27/disc-REV with its source. Without it: the newest whose tests
all passed. It needs the build VM up, with 5 GB free there and 5 GB of memory; nobody needs to be there while it runs.
--screens N: how many screens take pictures side by side (4).

HOW LONG: about 40 minutes with the VM to itself: 10 for the programs, 20 for the pictures on their four screens, 10 for the
rest. Beside others' work, up to twice that. (Reckoned from a rehearsal with programs that only pretended, and from 26 real
pictures: the first whole run will tell.)

WHAT COMES FROM WHERE. All that a picture shows besides the programs is read out of the ISO itself: the look, the icons, the
fonts, the wallpapers, the launchers, the Dock's and the App Store's lists, the release's name. The programs are built from
that disc's own source, for the VM's processor: the disc's are for the G4, and draw at its own size only, where the page's
pictures are at twice that. The person whose files, mail and days are in them is made up (sample-home.py).

WHAT IT DOES. It works on a copy of this folder, in out/site27/final/REV, so nothing here changes until the end. In the VM:
the disc's files, the programs, the sample home, then the pictures, a batch to a screen; each one is looked at by the script
(is it there, its size, is there anything in it, is Light light and Dark dark, is it like another), and one that isn't
right is taken once more. Then img/ is made from them, with img/disc.json, which says which disc they're from: its size and
sum, and which of the features that were in doubt it has (content.json's "optional"). On the Mac: img/ here is replaced
(the old one is kept in out/site27/final/REV/img-before), the bands are measured, and the page is built and checked.

A picture that couldn't be taken is named at the end. It's missing from the page then, never an old one, and build.py
--live refuses to go on without it: mend its tool and run --only NAME, or take it out of content.json.

THEN a person looks at every one, Light and Dark: out/site27/final/REV/sheets.
"""
import glob
import hashlib
import json
import os
import pathlib
import re
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time
from collections import OrderedDict
from concurrent.futures import ThreadPoolExecutor

REPO = str(next(p for p in pathlib.Path(__file__).resolve().parents if (p / ".git").exists()))      # (a copy of this folder in out/ finds it too)
HERE = os.path.dirname(os.path.abspath(__file__))
SITE = os.path.dirname(HERE)
OUT = os.path.join(REPO, "out", "site27", "final")
DISCS = os.path.join(REPO, "out", "disc27")
SLOT = os.path.join(REPO, "out", "main-merge", "vm-slot.sh")        # (the VM's queue, while there is one)
WORK = os.path.expanduser("~/work/site27-final")                    # (in the VM)
MAIL = "/var/tmp/site27-final-mail"
B, L = ("light", "dark"), ("light",)

# ------------------------------------------------------------------ the list
#
# Each capture: the tool that takes it (shoot-TOOL.sh, or boot-still.sh), its name there, Light and Dark or Light only, the
# batch it's taken in, the program, its window in logical pixels (the picture has twice as many; none: the whole screen) and
# what's in it. The page shows some whole; the others are what its close-ups are cut from (crops.json). Only those the page
# asks for are taken (build.py --pictures).

FULL = (2048, 1536)


# (these look the same in Light and Dark: Launchpad is always over a darkened wallpaper, and a sticky note has its own colour)
ALIKE = ("launchpad", "launchpad-folder", "app-stickies")


def row(tool, name, modes, batch, program, window, what, size=None):
    return {"tool": tool, "name": name, "modes": modes, "batch": batch, "program": program, "window": window, "what": what, "size": size}


LIST = OrderedDict([
    # The programs' own windows, whole
    ("app-files", row("apps", "files", B, "apps 1", "files", (940, 600), "the Pictures folder in the Gallery, one photograph large")),
    ("app-notes", row("apps", "notes", B, "apps 1", "notes", (880, 560), "a packing list for a walk, two things ticked")),
    ("app-calendar", row("apps", "calendar", B, "apps 1", "calendar", (980, 640), "the week of 14 December, with the red line at the time now")),
    ("app-contacts", row("apps", "contacts", B, "apps 1", "contacts", (880, 560), "a friend's card")),
    ("app-reminders", row("apps", "reminders", B, "apps 1", "reminders", (860, 540), "all of them, with when they're due")),
    ("app-voicememos", row("apps", "voicememos", B, "apps 1", "voicememos", (860, 520), "a recording and its waveform")),
    ("app-pictures", row("apps", "pictures", B, "apps 1", "pictures", (900, 640), "a photograph, with the Markup tools")),
    ("app-text", row("apps", "text", B, "apps 1", "text", (820, 540), "a plan for the walk, in plain text")),
    ("app-settings", row("apps", "settings", B, "apps 2", "settings", (780, 600), "Desktop & Dock, with Tasman's wallpapers")),
    ("app-update", row("apps", "update", B, "apps 2", "settings", (780, 600), "Software Update, with nothing newer")),
    ("app-terminal", row("apps", "terminal", B, "apps 2", "terminal", (760, 470), "a list of files, and the start of one")),
    ("app-dictionary", row("apps", "dictionary", B, "apps 2", "dictionary", (820, 540), "the entry for mineral")),
    ("app-fontbook", row("apps", "fontbook", B, "apps 2", "fontbook", (920, 580), "Inter, found by its name")),
    ("app-photos", row("apps", "photos", B, "apps 2", "photos", (960, 620), "the library, all photos")),
    ("app-calculator", row("apps", "calculator", B, "apps 2", "calculator", (237, 347), "nought")),
    ("app-music", row("apps", "music", B, "apps 3", "music", (960, 640), "Covers, from the middle of the shelf")),
    ("app-videos", row("apps", "videos", B, "apps 3", "videos", (960, 600), "the library")),
    ("app-books", row("apps", "books", B, "apps 3", "books", (920, 600), "the library, made-up novels")),
    ("app-lathe", row("apps", "lathe", B, "apps 3", "lathe", (980, 640), "a small program, two of its files side by side, and what it printed")),
    ("app-guide", row("apps", "guide", B, "apps 3", "guide", (940, 620), "the page of keyboard shortcuts")),
    ("app-backups", row("apps", "backups", B, "apps 3", "backups", (980, 600), "a day of the week before last, and a plan as it was then")),
    ("app-camera", row("apps", "camera", B, "apps 3", "camera", (640, 586), "a countdown over a photograph of the coast")),
    ("app-scan", row("apps", "scan", B, "apps 3", "scan", (860, 620), "a page of an album on a made-up scanner's glass, its photograph chosen")),
    ("app-passwords", row("apps", "passwords", B, "more", "passwords", (880, 540), "made-up websites, one chosen")),
    ("app-podcasts", row("apps", "podcasts", B, "more", "podcasts", (960, 620), "the shows followed, with an episode playing")),
    ("app-store", row("extra", "store", B, "more", "store", (960, 620), "the App Store's first page, from the disc's own list")),
    ("app-help", row("extra", "help", B, "more", "help", (649, 611), "a made-up session: what's running, and what was found and mended")),
    ("app-stickies", row("extra", "stickies", B, "more", "stickies", None, "three notes over the wallpaper", (940, 760))),
    ("app-browser", row("apps", "browser", B, "web", "browser", (960, 640), "an article in Reader, from a made-up site")),
    ("app-mail", row("extra", "mail", B, "mail", "mail", (1000, 640), "the inbox, with the newest conversation open")),
    # The desktop
    ("desktop-hero", row("desktop", "hero", B, "desktop", "shell", None, "the desktop with nothing open", FULL)),
    ("desktop-windows", row("desktop", "shadows", B, "desktop", "shell", None, "Files 560x390, Notes 500x320 and Music 580x372", FULL)),
    ("menubar", row("desktop", "menubar", B, "desktop", "files", (640, 420), "Files' File menu down", (1400, 900))),
    ("dock", row("desktop", "dock", B, "desktop", "shell", None, "the Dock magnified under the pointer", (1600, 336))),
    ("launchpad", row("desktop", "launchpad", B, "desktop", "shell", None, "every app", FULL)),
    ("search", row("desktop", "search", B, "desktop", "shell", None, "Search, for mineral", FULL)),
    ("allwindows", row("desktop", "allwindows", B, "desktop", "shell", None, "All Windows, with the three windows of desktop-windows", FULL)),
    # What the close-ups are cut from: the whole screen each time
    ("mail-banner", row("details", "mail-banner", B, "mail", "mail", (1000, 640), "new mail's notification, a moment after it came")),
    ("mail-invite", row("details", "mail-invite", B, "mail", "mail", (1000, 640), "an invitation to a book club: Accept, Maybe, Decline")),
    ("browser-menu", row("details", "browser-menu", B, "web", "browser", (960, 640), "the menu, at Request lighter version")),
    ("browser-blocker", row("details", "browser-blocker", B, "web", "browser", (960, 640), "the menu, at Turn off blocking for this site")),
    ("browser-reader", row("details", "browser-reader", B, "web", "browser", (960, 1300), "an article, and Reader's version beside it")),
    ("files-quicklook", row("details", "files-quicklook", B, "windows", "files", (900, 560), "Quick View of a photograph")),
    ("files-server", row("details", "files-server", B, "windows", "files", (860, 540), "Connect to Server, with three used before")),
    ("photos-import", row("details", "photos-import", B, "windows", "photos", (960, 620), "a camera's card with five photographs")),
    ("archive-sit", row("details", "archive-sit", B, "windows", "archive", (760, 460), "an old archive being opened, over its folder")),
    ("videos-play", row("details", "videos-play", B, "windows", "videos", None, "a film of the coast, with the controls")),
    ("videos-dvd", row("details", "videos-dvd", B, "windows", "videos", None, "a made-up DVD playing, with the controls")),
    ("music-cd", row("details", "music-cd", B, "windows", "music", (960, 640), "a CD's songs, with Import CD")),
    ("music-visualiser", row("details", "music-visualiser", B, "windows", "music", (960, 640), "the visualiser's aurora, over a song")),
    ("spelling", row("details", "spelling", B, "windows", "notes", (880, 560), "a word spelt wrong, with what it might be")),
    ("access-pane", row("details", "access-pane", B, "settings", "settings", (668, 620), "Accessibility: Seeing, with less movement chosen")),
    ("access-typing", row("details", "access-typing", B, "settings", "settings", (668, 620), "Accessibility: Keyboard")),
    ("access-text", row("details", "access-text", B, "settings", "settings", (668, 620), "Accessibility, with text at 150%")),
    ("access-contrast", row("details", "access-contrast", B, "settings", "reminders", (860, 540), "Reminders with stronger lines")),
    ("access-zoom", row("details", "access-zoom", B, "settings", "notes", (880, 560), "Zoom's strip along the foot of the screen")),
    ("update-inplace", row("details", "update-inplace", B, "settings", "settings", (780, 600), "Software Update: next year's release, ready to install")),
    ("update-all", row("details", "update-all", B, "settings", "settings", (780, 600), "Software Update, part of the way through one")),
    ("accents", row("details", "accents", B, "settings", "settings", (780, 600), "the accent colours")),
    ("corners", row("details", "corners", B, "settings", "settings", (780, 600), "Hot Corners, a choice at each")),
    ("settings-energy", row("details", "settings-energy", B, "settings", "settings", (780, 600), "Energy Saver")),
    ("store-updates", row("details", "store-updates", B, "settings", "store", (960, 620), "Updates: three apps with a newer version")),
    ("console-search", row("details", "console-search", B, "settings", "console", (920, 560), "a sample log, searched for usb")),
    ("disk-burn", row("details", "disk-burn", B, "settings", "diskutil", (900, 560), "the sheet for burning a disc image to a blank CD")),
    ("calc-14", row("details", "calc-14", B, "settings", "calculator", (237, 347), "14, after 2 + 3 x 4")),
    ("stacks", row("details", "stacks", B, "desk", "shell", None, "Documents fanned out from the Dock")),
    ("notify", row("details", "notify", B, "desk", "shell", None, "a notification from Calendar")),
    ("today", row("details", "today", B, "desk", "shell", None, "the panel at the right: the date, and the weather in Nelson")),
    ("screenshot", row("details", "screenshot", B, "desk", "shell", None, "the screenshot toolbar")),
    ("search-convert", row("details", "search-convert", B, "desk", "shell", None, "Search, for 12.4 km in miles")),
    ("volume", row("details", "volume", B, "desk", "shell", None, "the volume's overlay")),
    ("switch", row("details", "switch", B, "desk", "wm", None, "the app switcher, over Notes and Contacts")),
    ("snap", row("details", "snap", B, "desk", "wm", None, "Text 620x440 held at the left edge")),
    ("genie", row("details", "genie", B, "desk", "compositor", None, "Notes on its way into the Dock")),
    ("cube", row("details", "cube", B, "desk", "compositor", None, "the desktops turning")),
    ("wobbly", row("details", "wobbly", B, "desk", "compositor", None, "Notes swaying as it's dragged")),
    ("launchpad-folder", row("details", "launchpad-folder", B, "desk", "shell", None, "Launchpad's Utilities folder")),
    ("access-keys", row("details", "access-keys", B, "desk", "shell", None, "the Dock by keyboard, a ring round one icon")),
    ("tint", row("details", "tint", B, "desk", "shell", None, "the Dock, its icons all purple")),
    ("savers", row("details", "savers", L, "once", "savers", None, "the screen saver Aurora, in its test window")),
    ("lock", row("details", "lock", L, "once", "lock", None, "the lock screen")),
    ("installer-sheet", row("details", "installer", L, "once", "setup", None, "the installer asking before it erases a (pretend) disk")),
    ("installer", row("details", "installer", L, "once", "setup", None, "the installer copying, with its percentage")),
    ("welcome", row("details", "welcome", L, "once", "shell", None, "the welcome film's title")),
    ("boot", row("still", "boot", L, "stills", "splash", None, "the start-up screen, two thirds full of colour")),
    ("shutdown", row("still", "shutdown", L, "stills", "splash", None, "the shut-down screen, most of its colour gone")),
])
# Pictures that images.py and compose.sh make from others: the captures they need.
MADE = {"appearance": ["app-files"]}
# About how long each batch takes, in minutes (its waits, and a quarter more for the programs): the longest go first, so that no
# screen ends up waiting for one.
MINUTES = {"apps 1": 8, "settings, light": 6.5, "settings, dark": 6.5, "apps 3": 7, "more": 6, "apps 2": 5.5, "web": 4.5, "mail": 4.5,
           "windows, light": 4, "windows, dark": 4, "desk, light": 4, "desk, dark": 4, "desktop, dark": 3, "desktop, light": 2.5, "once": 2}
# What the batches need besides their pictures, before and after.
BEFORE = {"app-passwords": ["shots.sh", "x", "@/keychain-sample.sh"], "app-browser": ["web-sample.sh", "start"]}
AFTER = {"web": ["web-sample.sh", "stop"], "more": ["podcast-sample.sh", "stop"], "mail": ["mail-sample.sh", "stop"]}
# The programs, in three lots that are built side by side (after dav, words and play, which others take in).
LOTS = ["browser files mail settings lock wm calculator text fontbook backups",
        "shell help calendar music videos photos setup keychain stickies savers",
        "terminal lathe books contacts dictionary notes passwords pictures podcasts reminders voicememos console activity archive diskutil "
        "guide today camera scan"]
# A line of these in what a tool says: the picture isn't what it should be, whatever it looks like.
BAD = re.compile(r"no window|no glass|no blue button|shell died|no app |no Hot Corners|not our screen|belongs to something|no such picture|"
                 r"no picture |no shot |build failed|not in this source|No such file|command not found|Traceback|Permission denied")


# ------------------------------------------------------------------ on both sides

def say(text):
    print("%s  %s" % (time.strftime("%H:%M:%S"), text), flush=True)


class Failed(Exception):
    pass


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def save(path, what):
    with open(path + ".new", "w", encoding="utf-8") as f:
        json.dump(what, f, indent=1, ensure_ascii=False)
    os.replace(path + ".new", path)


def read(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def asked(site):
    """What the page asks for, name by name: whether img/ has it (build.py --pictures)."""
    r = subprocess.run([sys.executable, "-B", os.path.join(site, "build.py"), "--pictures"], capture_output=True, text=True)
    if r.returncode:
        raise Failed("build.py --pictures: %s" % (r.stderr.strip().splitlines() or ["?"])[-1])
    return OrderedDict(line.split("\t") for line in r.stdout.splitlines())


def captures(site, names, problems):
    """The captures those pictures are made from."""
    crops = load(os.path.join(site, "tools", "crops.json"))
    need = set()
    for n in names:
        if n.startswith("wall-"):                   # (the photographs: images.py's own)
            continue
        if n.startswith("x-"):
            if n not in crops:
                problems.append("%s: crops.json doesn't say where it's cut from" % n)
                continue
            from_ = [crops[n]["from"]]
        else:
            from_ = MADE.get(n, [n])
        for c in from_:
            if c in LIST:
                need.add(c)
            else:
                problems.append("%s: made from %s, which isn't in final.py's list" % (n, c))
    return [c for c in LIST if c in need]


# ------------------------------------------------------------------ on the Mac

def disc(rev):
    """(REV, its folder, its ISO): the one asked for, by its first letters, or the newest whose tests all passed."""
    found = []
    for d in glob.glob(os.path.join(DISCS, "disc-*")):
        r = os.path.basename(d)[5:]
        if not os.path.isfile(os.path.join(d, "src.tar")) or (rev and not (r.startswith(rev) or rev.startswith(r))):
            continue
        if not rev and not re.fullmatch(r"[0-9a-f]{7,40}", r):          # (a trial of the disc's own scripts)
            continue
        # (each of its tests' chains leaves its exit code in test/CHAIN.rc: vm-test.sh)
        chains = re.search(r"G4_CHAINS:-([a-z ]+)\}", read(os.path.join(d, "vm-test.sh")))
        ends = [os.path.join(d, "test", c + ".rc") for c in (chains.group(1) if chains else "boot install browser safe").split()]
        passed = all(read(e).strip() == "0" for e in ends)
        found.append((max(os.path.getmtime(e) for e in ends) if passed else 0, r, d, passed))
    if not rev:
        found = [f for f in found if f[3]]
    if not found:
        raise Failed("no disc %s in out/disc27" % rev if rev else "no disc in out/disc27 has passed all its tests yet: name one (REV)")
    _, r, d, passed = max(found)
    iso = os.environ.get("G4SITE_ISO") or os.path.join(REPO, "out", "g4linux-public-%s.iso" % r)
    if not os.path.isfile(iso):
        raise Failed("no %s" % iso)
    if not passed:
        say("NOTE: this disc's tests haven't all passed (%s)" % os.path.join(d, "test"))
    return r, d, iso


def in_vm(command, **k):
    """A command in the VM, by bin/forge; what it said, without the connection's own remarks."""
    r = subprocess.run([os.path.join(REPO, "bin", "forge"), "run", "bash", "-c", command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True, errors="replace", cwd=REPO, **k)
    return r.returncode, "\n".join(x for x in r.stdout.splitlines() if "mux_client" not in x and "ControlSocket" not in x)


def copy_site(F, keep):
    """This folder, as it is now, for the run to work on. keep: with the pictures the last run made."""
    to = os.path.join(F, "site", "tasman")
    skip = shutil.ignore_patterns("public", "live", "img", ".vercel", ".env*", "__pycache__", ".DS_Store")
    shutil.copytree(SITE, to, ignore=skip, dirs_exist_ok=keep)
    os.makedirs(os.path.join(to, "img"), exist_ok=True)
    os.makedirs(os.path.join(F, "site", "data"), exist_ok=True)
    release = os.path.join(REPO, "site", "data", "release.json")
    if os.path.exists(release):
        shutil.copyfile(release, os.path.join(F, "site", "data", "release.json"))


def start(F, job):
    save(os.path.join(F, "job.json"), job)
    log = os.path.join(F, "log")
    open(log, "w").close()
    me = os.path.join(F, "site", "tasman", "tools", "final.py")
    # (one plain command in the background, its three files its own: anything else would keep this end waiting for it)
    code, said = in_vm("cd /; G4SITE_STANDINS='%s' setsid nohup nice -n %d python3 -B '%s' --vm '%s' > '%s' 2>&1 < /dev/null & disown; exit 0"
                       % (os.environ.get("G4SITE_STANDINS", ""), 15 if job["pretend"] else 5, me, F, log))
    if code:
        raise Failed("the VM isn't there (bin/forge up): %s" % said[-300:])


def follow(F):
    """The VM's side, line by line, to its last."""
    log, at, quiet = os.path.join(F, "log"), 0, time.time()
    while True:
        text = read(log)
        whole = text[:text.rfind("\n") + 1]
        for line in whole[at:].splitlines():
            print(line, flush=True)
            quiet = time.time()
            if re.match(r"\S+  VM: ", line):
                return line.split("VM: ", 1)[1]
        at = len(whole)
        if time.time() - quiet > 300:
            code, said = in_vm("p=$(cat ~/work/site27-final/pid 2>/dev/null); [ -n \"$p\" ] && tr '\\0' ' ' < /proc/$p/cmdline | grep -q 'final.py --vm' && echo there")
            if "there" not in said:
                raise Failed("its side in the VM has stopped without a word: %s" % log)
            quiet = time.time()
        time.sleep(2)


def finish(F, job):
    """The pictures into this folder; the bands measured; the page built and looked at."""
    result = load(os.path.join(F, "result.json"))
    copy = os.path.join(F, "site", "tasman")
    if job["pretend"]:                      # (a rehearsal: nothing of it goes further than its own folder)
        site = copy
    else:
        site, mine = SITE, os.path.join(SITE, "img")
        before = os.path.join(F, "img-before")
        if os.path.exists(mine):
            os.rename(mine, before if not os.path.exists(before) else "%s-%s" % (before, time.strftime("%d-%H%M%S")))
        shutil.copytree(os.path.join(copy, "img"), mine)
        crops = os.path.join(SITE, "tools", "crops.json")
        if read(crops) == read(os.path.join(F, "crops-before.json")):
            shutil.copyfile(os.path.join(copy, "tools", "crops.json"), crops)
        else:
            say("NOTE: tools/crops.json changed here since this began: its boxes weren't brought over")
        say("img/ is this disc's now (what was there: %s)" % before)
    page(site, F, look=not job["pretend"])
    built = subprocess.run([sys.executable, "-B", os.path.join(site, "build.py")], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True).stderr
    missing = sorted({n for n, have in asked(site).items() if have != "have"} | set(re.findall(r"not made yet: (\S+)", built)))      # (icons too)
    for name, why in sorted(result["failed"].items()):
        say("NOT TAKEN: %s: %s" % (name, why))
    for name, why in sorted(result["look"].items()):
        say("LOOK AT: %s: %s" % (name, why))
    say("sheets, for a person to look at every one, Light and Dark: %s" % os.path.join(F, "sheets"))
    made = load(os.path.join(site, "img", "manifest.json"))
    shut = [n for n in asked(site) if n.startswith("x-") and n in made and "large" not in made[n]]
    if shut:
        say("NOTE: nothing larger to open for %s" % " ".join(shut))
    if missing:
        raise Failed("%d of the page's pictures aren't there: %s" % (len(missing), " ".join(missing)))


def page(site, F, look):
    """The page built with its pictures, its bands measured, built again, and checked in a browser."""
    def build():
        r = subprocess.run([sys.executable, "-B", os.path.join(site, "build.py")], capture_output=True, text=True)
        if r.returncode:
            raise Failed("build.py: %s" % r.stderr.strip()[-400:])
        return r.stdout.strip().splitlines()[-1]
    build()
    with socket.socket() as s:              # (a free port: another server on it would be looked at instead of this one)
        s.bind(("127.0.0.1", 0))
        port = str(s.getsockname()[1])
    node = shutil.which("node")
    if not node:
        say("NOTE: no node here: the bands weren't measured, nor the page looked at")
        return
    server = subprocess.Popen([sys.executable, "-B", os.path.join(site, "tools", "serve.py"), os.path.join(site, "public"),
                               os.path.join(site, "vercel.json"), port], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    env = dict(os.environ, G4_PREVIEW_URL="http://127.0.0.1:%s/" % port)
    try:
        time.sleep(1.5)
        for tool in ("band-heights.mjs", None, "check-page.mjs", "check-large.mjs") + (("preview.mjs",) if look else ()):
            if tool is None:
                say(build())
                continue
            r = subprocess.run([node, os.path.join(site, "tools", tool)], env=env, capture_output=True, text=True, timeout=900)
            with open(os.path.join(F, tool + ".log"), "w") as f:
                f.write(r.stdout + r.stderr)
            say("%s: %s" % (tool, (r.stdout.strip().splitlines() or [r.stderr.strip()[-200:]])[-1]))
    finally:
        server.terminate()


def show_list():
    print("The page's pictures (Light and Dark, unless it says Light; a window's size is in logical pixels, and its picture has\n"
          "twice as many each way). \"screen\": the whole of it is taken, 2048x1536, and the page's close-up is cut from that.\n")
    crops = load(os.path.join(HERE, "crops.json"))
    want = asked(SITE)
    uses = {}
    for n in want:
        for c in ([crops[n]["from"]] if n in crops else MADE.get(n, [n])):
            uses.setdefault(c, []).append(n)
    batch = None
    for c, x in LIST.items():
        if x["batch"] != batch:
            batch = x["batch"]
            print("%s" % batch)
        w = "%dx%d" % x["window"] if x["window"] else ""
        print("  %-17s %-11s %-8s %-8s %s%s\n  %17s on the page: %s" % (
            c, x["program"], w or "-", "screen" if x["tool"] == "details" else "part" if x["size"] and x["size"] != FULL else "screen" if x["size"] else "window",
            x["what"], "" if x["modes"] == B else " (Light)", "", " ".join(uses.get(c, ["(nothing now)"]))))


def main(args):
    flags = {a for a in args if a.startswith("--") and a not in ("--only", "--screens")}
    only, screens, rest, i = [], 4, [], 0
    while i < len(args):
        if args[i] == "--only" and i + 1 < len(args):
            only = args[i + 1].split(",")
            i += 1
        elif args[i] == "--screens" and i + 1 < len(args):
            screens = max(1, min(6, int(args[i + 1])))
            i += 1
        elif not args[i].startswith("--"):
            rest.append(args[i])
        i += 1
    if "--list" in flags:
        return show_list()
    if "--clean" in flags:
        code, said = in_vm("python3 -B '%s' --vm-clean" % os.path.abspath(__file__))
        print(said)
        return
    if "--stop" in flags:
        print(in_vm("python3 -B '%s' --vm-stop" % os.path.abspath(__file__))[1])
        return
    began = time.time()
    if "--finish" in flags:                         # (the run named, or the last one begun)
        runs = sorted((os.path.getmtime(os.path.join(d, "log")), d) for d in glob.glob(os.path.join(OUT, (rest[0] if rest else "") + "*"))
                      if os.path.exists(os.path.join(d, "log")) and "-before-" not in d)
        if not runs:
            raise Failed("there's no run to follow")
        F = runs[-1][1]
        say("following %s" % F)
    else:
        rev, folder, iso = disc(rest[0] if rest else None)
        F = os.path.join(OUT, rev + ("-check" if "--check" in flags else ""))
        code, said = in_vm("p=$(cat ~/work/site27-final/pid 2>/dev/null); [ -n \"$p\" ] && tr '\\0' ' ' < /proc/$p/cmdline 2>/dev/null | grep -q 'final.py --vm' && echo there; exit 0")
        if code:
            raise Failed("the VM isn't there (bin/forge up): %s" % said[-300:])
        if "there" in said:
            raise Failed("a run is going already: --finish follows it, --stop ends it")
        more = "--go-on" in flags
        if only and not os.path.exists(os.path.join(F, "result.json")):
            raise Failed("--only adds to a whole run of this disc, and there hasn't been one")
        if more and not os.path.isdir(os.path.join(F, "raw")):
            raise Failed("there's no run of this disc to go on with")
        if not only and not more and os.path.exists(F):
            os.rename(F, "%s-before-%s" % (F, time.strftime("%d-%H%M%S")))
        os.makedirs(F, exist_ok=True)
        size = os.path.getsize(iso)
        with open(iso, "rb") as f:
            digest = hashlib.file_digest(f, "sha256").hexdigest() if hasattr(hashlib, "file_digest") else hashlib.sha256(f.read()).hexdigest()
        said = read(os.path.join(folder, "sha256")).split()
        if said and said[0] != digest:
            raise Failed("%s isn't the disc that was tested: its sum is %s, and %s/sha256 has %s" % (iso, digest, folder, said[0]))
        say("%s: %d bytes, %s" % (os.path.basename(iso), size, "its sum is the tested one's" if said else "no sum to compare it with"))
        copy_site(F, bool(only) or more)
        shutil.copyfile(os.path.join(SITE, "tools", "crops.json"), os.path.join(F, "crops-before.json"))
        job = {"rev": rev, "iso": iso, "src": os.path.join(folder, "src.tar"), "bytes": size, "sha256": digest, "only": only, "more": more,
               "check": "--check" in flags, "screens": screens, "pretend": bool(os.environ.get("G4SITE_STANDINS"))}
        start(F, job)
    job = load(os.path.join(F, "job.json"))
    end = follow(F)
    if end.startswith("FAILED"):
        raise Failed(end[8:].strip() or "see %s" % os.path.join(F, "log"))
    if job["check"]:
        print("READY: %s" % end)
        return
    finish(F, job)
    print("PICTURES DONE: %s, in %d minutes" % (end, round((time.time() - began) / 60)))


# ------------------------------------------------------------------ in the VM

class Run:
    def __init__(self, F):
        self.F = F
        self.job = load(os.path.join(F, "job.json"))
        self.site = os.path.join(F, "site", "tasman")
        self.tools = os.path.join(self.site, "tools")
        self.raw, self.detail = os.path.join(F, "raw"), os.path.join(F, "detail")
        self.root, self.src = os.path.join(WORK, "root"), os.path.join(WORK, "src")
        self.build = os.path.join(WORK, "build")
        self.problems, self.children, self.lock = [], set(), threading.Lock()
        standins = os.environ.get("G4SITE_STANDINS", "")       # (programs that only pretend, first on the PATH: a rehearsal)
        self.pretend = bool(standins)
        self.env = dict(os.environ, G4SITE_WORK=WORK, G4SITE_DISC="1", G4SITE_ROOT=self.root, G4SITE_SRC=self.src, G4SITE_BUILD=self.build,
                        G4SITE_OUT=self.raw, G4SITE_DETAIL=self.detail, G4SITE_MAILSRV=MAIL, TMPDIR=os.path.join(WORK, "tmp"),
                        PATH=(standins + ":" if standins else "") + os.environ["PATH"])
        for d in (WORK, os.path.join(WORK, "tmp"), self.raw, self.detail, os.path.join(F, "logs")):
            os.makedirs(d, exist_ok=True)

    # ---- commands

    def call(self, command, log=None, limit=1800, slot=None, **env):
        """Run it, and give (its exit code, all it said). With slot, once the VM's queue has a place for it."""
        if slot and os.path.exists(SLOT) and not self.pretend:
            command = ["bash", SLOT, slot] + command
        p = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, text=True, errors="replace",
                             env=dict(self.env, **env), start_new_session=True, cwd=WORK)
        with self.lock:
            self.children.add(p)
        try:
            said = p.communicate(timeout=None if slot else limit)[0]
        except subprocess.TimeoutExpired:
            os.killpg(p.pid, signal.SIGTERM)
            said = p.communicate()[0] + "\nended after %d minutes: no picture " % (limit // 60)
        finally:
            with self.lock:
                self.children.discard(p)
        if log:
            with open(os.path.join(self.F, "logs", log), "a") as f:
                f.write("$ %s\n%s\n" % (" ".join(command), said))
        return p.returncode, said

    def must(self, what, command, **k):
        code, said = self.call(command, **k)
        if code:
            raise Failed("%s: %s" % (what, " / ".join(said.strip().splitlines()[-3:])))
        return said

    def tool(self, name, *a):
        return ["bash", os.path.join(self.tools, name)] + [x.replace("@/", self.tools + "/") for x in a]

    # ---- is it all there?

    def room(self, need):
        free = shutil.disk_usage(WORK).free / 1e9
        mem = int(re.search(r"MemAvailable:\s+(\d+)", read("/proc/meminfo")).group(1)) / 1e6
        if free < need or mem < 4:
            raise Failed("the VM has %.1f GB of disk and %.1f GB of memory free: it needs %.1f and 4" % (free, mem, need))
        return free, mem

    def machine(self):
        for p in ("Xvfb xdotool xprop xwininfo xsetroot xkill display compare convert identify rsvg-convert dbus-daemon notify-send gdbus "
                  "dovecot doveadm openssl curl ss ffmpeg dvdauthor genisoimage unsquashfs xorriso gcc make pkg-config sudo").split():
            if not shutil.which(p, path=self.env["PATH"] + ":/usr/sbin:/sbin"):
                self.problems.append("the VM has no %s" % p)
        for m in ("gtk+-3.0", "webkit2gtk-4.1", "gstreamer-1.0", "epoxy", "libxml-2.0", "sqlite3"):
            if subprocess.run(["pkg-config", "--exists", m]).returncode:
                self.problems.append("the VM has no %s to build with" % m)
        if not os.path.isdir(os.path.join(OUT, "dictdata")):
            self.problems.append("no %s: Dictionary's words, for its picture and Search's" % os.path.join(OUT, "dictdata"))
        sit = os.path.join(REPO, "overlay", ".shchk", "archive-mac", "files", "big-lzw.sit")
        if not os.path.exists(sit):
            self.problems.append("no %s: the old archive that archive-sit opens" % sit)

    def files(self):
        """The disc's own files, and its source."""
        if read(os.path.join(WORK, "rev")) == self.job["rev"] and os.path.isdir(self.root) and os.path.isdir(self.src):
            say("the disc's files are here from before")
            return
        free, mem = self.room(5)
        for d in os.listdir(WORK):              # (another disc's)
            if d not in ("pid", "tmp"):
                path = os.path.join(WORK, d)
                shutil.rmtree(path) if os.path.isdir(path) and not os.path.islink(path) else os.remove(path)
        said = self.must("reading the ISO", ["xorriso", "-indev", self.job["iso"], "-find", "/g4linux/root.sfs", "-exec", "report_lba", "--"])
        lba = re.search(r"File data lba:\s*\d+\s*,\s*(\d+)", said)
        if not lba:
            raise Failed("no /g4linux/root.sfs in %s" % self.job["iso"])
        # (straight out of the ISO: nothing is mounted, and nothing needs root)
        self.must("the disc's files", ["unsquashfs", "-no-progress", "-no-xattrs", "-processors", "3", "-offset", str(int(lba.group(1)) * 2048), "-d", self.root,
                  self.job["iso"], "usr/share/icons", "usr/share/fonts", "usr/share/g4linux", "usr/share/themes", "usr/share/applications",
                  "usr/share/hunspell", "Applications", "etc/fonts", "etc/xdg", "etc/os-release", "usr/lib/os-release", "usr/bin/g4-*"])
        os.makedirs(self.src)
        self.must("the disc's source", ["tar", "-xf", self.job["src"], "-C", self.src])
        with open(os.path.join(WORK, "rev"), "w") as f:
            f.write(self.job["rev"])
        say("the disc's own files: %s; the VM has %.1f GB of disk and %.1f of memory" % (
            re.sub(r'.*PRETTY_NAME="?([^"\n]*).*', r"\1", read(os.path.join(self.root, "etc/os-release")), flags=re.S), free, mem))

    def features(self):
        """Which of content.json's features in doubt this disc has."""
        launchers = "".join(read(f) for f in glob.glob(self.root + "/Applications/**/*.desktop", recursive=True) + glob.glob(self.root + "/usr/share/applications/*.desktop"))
        names = os.listdir(os.path.join(self.src, "kernel", "patches", "linux")) if os.path.isdir(os.path.join(self.src, "kernel", "patches", "linux")) else []
        config = "".join(read(f) for f in glob.glob(os.path.join(self.src, "kernel", "config", "*")))
        has = [a for a in ("backups", "camera", "scan", "maps") if re.search(r"^Exec=.*\bg4-%s\b" % a, launchers, re.M)]
        if any("aty128" in n for n in names):
            has.append("rage128")
        if any("emac" in n for n in names):
            has.append("emac")
        if re.search(r"^CONFIG_PATA_CMD64X=y", config, re.M):       # (the first Power Mac G4's own disk controller, in the kernel itself)
            has.append("pci")
        if os.path.exists(os.path.join(self.root, "usr/bin/g4-splash-down")):
            has.append("shutdown")
        return has

    def same(self):
        """The disc was made from this source, as far as files that go on it unchanged can show."""
        for a, b in (("branding/desktop/theme", "usr/share/themes/G4"), ("branding/art/wallpapers/g4", "usr/share/g4linux/wallpapers"),
                     ("shell/store.conf", "usr/share/g4linux/shell/store.conf"), ("shell/dock.conf", "usr/share/g4linux/shell/dock.conf"),
                     ("shell/menu.conf", "usr/share/g4linux/shell/menu.conf")):
            a, b = os.path.join(self.src, a), os.path.join(self.root, b)
            for path in ([a] if os.path.isfile(a) else [os.path.join(d, f) for d, _, fs in os.walk(a) for f in fs]):
                other = b if path == a else os.path.join(b, os.path.relpath(path, a))
                if os.path.exists(other) and open(path, "rb").read() != open(other, "rb").read():
                    say("NOTE: the disc's %s isn't the one in its source" % os.path.relpath(other, self.root))

    def fits(self):
        """The changes for a screen of twice the size still fit this source's window manager, shell and compositor."""
        d = os.path.join(WORK, "fit")
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        shutil.copytree(os.path.join(self.src, "apps", "wm"), os.path.join(d, "wm"))
        shutil.copytree(os.path.join(self.src, "shell"), os.path.join(d, "shell"))
        for a in ("files", "photos", "music"):
            shutil.copytree(os.path.join(self.src, "apps", a), os.path.join(d, a))
        for command in (["python3", "-B", os.path.join(self.tools, "wm2x.py"), os.path.join(d, "wm")],
                        ["python3", "-B", os.path.join(self.tools, "shell2x.py"), os.path.join(d, "shell")],
                        *(["python3", "-B", os.path.join(self.tools, "sharp2x.py"), a, os.path.join(d, a)] for a in ("shell", "files", "photos", "music")),
                        self.tool("comp2x.sh")):
            code, said = self.call(command, G4SITE_BUILD=os.path.join(d, "b"), G4SITE_DRY="1")
            if code:
                self.problems.append(said.strip().splitlines()[-1] if said.strip() else "%s: exit %d" % (command[-1], code))
        shutil.rmtree(d)

    def ready(self):
        self.machine()
        self.files()
        has = self.features()
        save(os.path.join(self.site, "img", "disc.json"), {"bytes": self.job["bytes"], "sha256": self.job["sha256"], "has": has, "taken": time.strftime("%Y-%m-%d")})
        say("features that were in doubt, on this disc: %s" % (", ".join(has) or "none"))
        self.asked = asked(self.site)
        self.need = captures(self.site, self.asked, self.problems)
        crops = load(os.path.join(self.tools, "crops.json"))
        for n in self.asked:
            if n in crops and not crops[n]["box"] and LIST.get(crops[n]["from"], {}).get("tool") != "details":
                self.problems.append("%s: crops.json has no box for it" % n)
        for c in self.need:
            p = LIST[c]["program"]
            if p != "splash" and not os.path.isdir(os.path.join(self.src, p if p in ("shell", "browser", "help") else "apps/" + {"store": "../shell", "compositor": "../shell"}.get(p, p))):
                self.problems.append("%s: %s isn't in the disc's source" % (c, p))
            if p not in ("splash", "savers") and not os.path.exists(os.path.join(self.root, "usr", "bin", {"setup": "g4-installer"}.get(p, "g4-" + p))):
                self.problems.append("%s: there's no %s on this disc: take it out of content.json, or it isn't the disc the page is about" % (c, p))
        old = [f for f in glob.glob(self.root + "/Applications/**/*", recursive=True) + glob.glob(self.root + "/usr/share/applications/*") if "claude" in f.lower()]
        if old:                                     # (out of G4 Linux since 22 December: no picture may have it)
            self.problems.append("the disc still has %s" % ", ".join(os.path.basename(f) for f in old))
        self.same()
        self.fits()
        if self.job["only"]:
            wanted = captures(self.site, [n for n in self.job["only"] if n not in LIST], self.problems)
            wanted += [n for n in self.job["only"] if n in LIST]
            self.need = [c for c in LIST if c in wanted]
        if self.problems:
            for p in self.problems:
                say("PROBLEM: %s" % p)
            if not self.pretend:
                raise Failed("%d things to put right first" % len(self.problems))
        n = sum(len(LIST[c]["modes"]) for c in self.need)
        what = "again: %s" % ", ".join(self.job["only"]) if self.job["only"] else "%d of the page's pictures" % len([a for a in self.asked if not a.startswith("wall-")])
        say("to make %s, from %d captures (%d with Dark)" % (what, len(self.need), n))
        return n

    # ---- the batches

    def tasks(self, need):
        """The commands that take these captures, in order: [(command, captures, mode)]."""
        out = []
        for c in need:
            x = LIST[c]
            if c in BEFORE:
                out.append((BEFORE[c], [], ""))
            if x["tool"] == "apps":
                out.append((["shoot-apps.sh", x["name"]], [c], ""))
        for tool in ("extra", "desktop", "details"):
            for mode in B:
                cs = [c for c in need if LIST[c]["tool"] == tool and mode in LIST[c]["modes"]]
                names = list(OrderedDict.fromkeys(LIST[c]["name"] for c in cs))
                if names:
                    if tool == "details" and any(LIST[c]["batch"] == "web" for c in cs) and "app-browser" not in need:
                        out.append((BEFORE["app-browser"], [], ""))
                    out.append((["shoot-%s.sh" % tool, mode] + names, cs, mode))
        return out

    def plan(self, need):
        """These captures in their batches: Light and Dark apart where a batch has only close-ups or the desktop."""
        self.batches = OrderedDict()
        for c in need:
            b = LIST[c]["batch"]
            if b == "stills":
                continue
            if b in ("windows", "settings", "desk", "desktop"):
                for mode in B:
                    self.batches.setdefault("%s, %s" % (b, mode), []).append(c)
            else:
                self.batches.setdefault(b, []).append(c)
        self.batches = OrderedDict(sorted(self.batches.items(), key=lambda kv: -MINUTES.get(kv[0], 3)))
        say("%d captures to take, in %d batches on %d screens" % (sum(len(LIST[c]["modes"]) for c in need), len(self.batches), self.job["screens"]))

    def batch(self, n, name, tasks, after=()):
        """One batch on screen N, from the screen's start to its end, inside its place in the queue (final.py --batch)."""
        file = os.path.join(self.F, "logs", "%s.json" % re.sub(r"\W+", "-", name))
        save(file, {"screen": n, "tasks": tasks, "after": list(after)})
        self.call(["python3", "-B", os.path.join(self.tools, "final.py"), "--batch", self.F, file], slot="site27-pictures-%d" % n)
        return load(file).get("said", {})

    def run_batch(self, file):
        job = load(file)
        n, said = str(job["screen"]), {}
        self.env["G4SITE_BATCH"] = os.path.basename(file)[:-5]
        log = os.path.basename(file)[:-5] + ".log"
        home = os.path.join(WORK, "s" + n)
        shutil.rmtree(home, ignore_errors=True)            # (each batch on a fresh copy of the home)

        def screen(*command):
            return self.call(self.tool("screens.sh", n, *command), log=log)[1]
        t0 = time.time()
        first = screen("new") + screen("shots.sh", "shell") + screen("shots.sh", "wall")
        if BAD.search(first):
            said["*"] = BAD.search(first).group(0) + ", as the screen started"
        seen = set()
        for command, names, mode in job["tasks"]:
            if command[0] == "shoot-details.sh" and mode not in seen:           # (the desktop with nothing on it, to compare them with)
                seen.add(mode)
                screen("shots.sh", "mode", mode)
                time.sleep(0 if self.pretend else 6)
                screen("shots.sh", "still", os.path.join(self.F, "bare-%s-%s.png" % (mode, n)))
            for c in names:
                for m in ([mode] if mode else LIST[c]["modes"]):
                    for f in (os.path.join(self.where(c), "%s-%s.png" % (c, m)),):
                        if os.path.exists(f):
                            os.remove(f)
            text, now, about = screen(*command), None, names
            for line in text.splitlines():
                h = re.match(r"== (\S+) \((\w+)\)", line)
                if h:
                    about = [c for c in names if LIST[c]["name"] == h.group(1)]
                    now = h.group(2)
                elif BAD.search(line) and len(about) <= 2:
                    for c in about:
                        said.setdefault(c, "%s%s" % (line.strip()[:120], " (%s)" % now if now else ""))
                elif BAD.search(line):
                    say("%s: %s" % (command[0], line.strip()[:160]))
        for command in job["after"]:
            screen(*command)
        screen("quit")
        job["said"], job["seconds"] = said, round(time.time() - t0)
        save(file, job)
        shutil.rmtree(home, ignore_errors=True)

    # ---- looking at what was taken

    def where(self, c):
        return self.detail if LIST[c]["tool"] in ("details", "still") else self.raw

    def judge(self, need, said):
        """{capture: what's wrong with it}, for those that can't be right; and those to look at with more care."""
        from PIL import Image, ImageChops, ImageStat

        def differ(a, b):
            """How many points differ between two pictures (of one size, each half the screen's)."""
            return ImageChops.difference(a, b).convert("L").point(lambda v: 255 if v > 20 else 0).histogram()[255]
        bare = {}
        for mode in B:
            for f in sorted(glob.glob(os.path.join(self.F, "bare-%s-*.png" % mode)))[:1]:
                bare[mode] = Image.open(f).convert("RGB").reduce(2)

        def one(c):
            """(what's wrong, what to look at, {mode: (its size, a very small copy)})"""
            x, half, small = LIST[c], {}, {}
            wrong = look = None
            for mode in x["modes"]:
                try:
                    with Image.open(os.path.join(self.where(c), "%s-%s.png" % (c, mode))) as im:
                        w, h = im.size
                        half[mode] = im.convert("RGB").reduce(2)
                except (OSError, SyntaxError):
                    return "there's no picture in %s" % mode.capitalize(), None, {}
                if x["size"] or x["tool"] in ("details", "still"):
                    if (w, h) != (x["size"] or FULL):
                        wrong = "%dx%d in %s, not %dx%d" % ((w, h, mode.capitalize()) + (x["size"] or FULL))
                elif not (abs(w - 2 * x["window"][0] - 4) <= 24 and min(abs(h - 2 * x["window"][1] - 4), abs(h - 2 * x["window"][1] - 54)) <= 24):
                    wrong = "%dx%d in %s, and its window should be %dx%d" % ((w, h, mode.capitalize()) + x["window"])
                little = half[mode].resize((96, 72), Image.BOX)
                if max(ImageStat.Stat(little).stddev) < 3:
                    wrong = "nothing in it, in %s" % mode.capitalize()
                small[mode] = ((w, h), little)
                if x["tool"] == "details" and c != "welcome" and mode in bare and not wrong and differ(half[mode], bare[mode]) < 750:
                    wrong = "only the desktop, in %s" % mode.capitalize()
            if len(half) == 2 and not wrong:
                if c not in ALIKE and half["light"].size == half["dark"].size and differ(half["light"], half["dark"]) < 750:
                    wrong = "Light and Dark are the same"
                elif x["tool"] != "details" and ImageStat.Stat(small["light"][1].convert("L")).mean[0] < ImageStat.Stat(small["dark"][1].convert("L")).mean[0] - 1:
                    look = "its Light is darker than its Dark"
            return wrong or said.get(c), look, small
        wrong, look, all_small = {}, {}, {}
        with ThreadPoolExecutor(4) as pool:
            for c, (w, l, small) in zip(need, pool.map(one, need)):
                if w:
                    wrong[c] = w
                if l:
                    look[c] = l
                for mode, s in small.items():
                    all_small[(c, mode)] = s
        keys = sorted(all_small)
        for i, a in enumerate(keys):
            for b in keys[i + 1:]:
                if a[0] != b[0] and a[1] == b[1] and all_small[a][0] == all_small[b][0] and \
                        sum(ImageStat.Stat(ImageChops.difference(all_small[a][1], all_small[b][1])).mean) < 0.3:
                    look.setdefault(b[0], "very like %s, in %s" % (a[0], b[1].capitalize()))
        return wrong, look

    # ---- the whole of it

    def programs(self):
        mark = os.path.join(self.build, ".built")
        if read(mark) == self.job["rev"]:
            say("the programs are here from before")
            return
        t = time.time()
        shutil.rmtree(self.build, ignore_errors=True)
        self.must("copying the programs", self.tool("build-apps.sh", "copy"), log="build.log")
        self.must("dav, words and play", self.tool("build-apps.sh", "dav", "words", "play"), log="build.log", G4SITE_COPIED="1")
        said, lots = [], []
        for i, lot in enumerate(LOTS):
            lots.append(threading.Thread(target=lambda i=i, lot=lot: said.append(
                self.call(self.tool("build-apps.sh", *lot.split()), log="build-%d.log" % (i + 1), slot="site27-build-%d" % (i + 1), G4SITE_COPIED="1")[1])))
            lots[-1].start()
        for x in lots:
            x.join()
        self.must("the compositor", self.tool("comp2x.sh"), log="build.log")
        bad = sorted(re.findall(r"^(\S+)\s+exit=(?!0 )\d+", "\n".join(said), re.M)) + re.findall(r"^\S+: (?:not made|its test build failed|\S+ changed).*", "\n".join(said), re.M)
        if bad:
            say("NOT BUILT: %s (%s)" % (", ".join(bad), os.path.join(self.F, "logs")))
        for p in ("settings/g4-settingsd", "vmshot"):
            if not os.path.exists(os.path.join(self.build, p)):
                raise Failed("%s wasn't built: %s" % (p, os.path.join(self.F, "logs")))
        with open(mark, "w") as f:
            f.write(self.job["rev"])
        say("the programs: built in %d minutes" % round((time.time() - t) / 60))

    def samples(self):
        """What's in the pictures, once for all the screens."""
        if not os.path.exists(os.path.join(WORK, "dictdata")):
            shutil.copytree(os.path.join(OUT, "dictdata"), os.path.join(WORK, "dictdata"))
        home = os.path.join(WORK, "home", "aroha")
        if not os.path.exists(os.path.join(home, ".day")):
            self.must("the sample home", ["python3", "-B", os.path.join(self.tools, "sample-home.py"), home], log="samples.log")
        if not os.path.exists(os.path.join(WORK, "tasman-summer.iso")):
            self.must("the sample DVD", ["python3", "-B", os.path.join(self.tools, "sample-discs.py"), "dvd", os.path.join(WORK, "tasman-summer.iso")], log="samples.log")
        if not os.path.exists(MAIL):
            self.must("the sample mailbox", self.tool("mail-sample.sh", "setup"), log="samples.log")

    def shared(self):
        """What the first screen makes for them all: the window manager and the shell at twice the size, and their data."""
        t = time.time()
        said = self.call(self.tool("screens.sh", "1", "new"), log="screen.log")[1]
        self.call(self.tool("screens.sh", "1", "quit"), log="screen.log")
        for p in ("wm2x/g4-wm", "shell2/g4-shell", "shell2/g4-store", "shell2/g4-welcome", "comp2x/g4-compositor"):
            if not os.path.exists(os.path.join(self.build, p)):
                raise Failed("%s wasn't built: %s" % (p, " / ".join(said.strip().splitlines()[-3:])))
        say("the window manager and the shell at twice the size: %d s" % (time.time() - t))

    def heard(self, batch, captures, got):
        """What a batch's tools said was wrong, in place of what was said before about the same captures (kept in said.json,
        for a run that goes on with this one)."""
        for b, about in self.said.items():
            if b in (batch, "again") or batch == "again":
                for c in captures:
                    about.pop(c, None)
        self.said.setdefault(batch, {}).update(got)
        save(os.path.join(self.F, "said.json"), self.said)

    def complaints(self):
        return {c: why for about in self.said.values() for c, why in about.items()}

    def take(self):
        need, kept = self.need, os.path.join(self.F, "said.json")
        self.said = load(kept) if os.path.exists(kept) else {}
        if self.job.get("more"):
            wrong = self.judge(self.need, self.complaints())[0]
            need = [c for c in self.need if c in wrong]
            say("%d of the %d captures are here from before%s" % (len(self.need) - len(need), len(self.need),
                "; to take: " + ", ".join("%s (%s)" % (c, wrong[c]) for c in need) if need else ""))
        self.plan(need)
        todo, lock, twice = list(self.batches.items()), threading.Lock(), set()

        def worker(n):
            while True:
                with lock:
                    if not todo:
                        return
                    name, cs = todo.pop(0)
                t, mode = time.time(), name.rsplit(", ", 1)[1] if ", " in name else None
                tasks = [x for x in self.tasks(cs) if not (mode and x[2] and x[2] != mode)]
                got = self.batch(n, name, tasks, [AFTER[name]] if name in AFTER else [])
                with lock:
                    start = got.pop("*", None)
                    if start and name not in twice:         # (no desktop to take them on: the batch from its start, once more)
                        twice.add(name)
                        todo.append((name, cs))
                        say("screen %d: %s: %s: again" % (n, name, start))
                        continue
                    self.heard(name, cs, got)
                    say("screen %d: %s: %d captures, %.1f minutes" % (n, name, sum(len(x[1]) * (1 if x[2] else 2) for x in tasks), (time.time() - t) / 60))
        workers = [threading.Thread(target=worker, args=(n,)) for n in range(1, self.job["screens"] + 1)]
        for w in workers:
            w.start()
        for w in workers:
            w.join()
        if any(LIST[c]["tool"] == "still" for c in need):
            self.call(self.tool("boot-still.sh"), log="stills.log")
        wrong, look = self.judge(self.need, self.complaints())
        if wrong:
            # Once more, one after the other, with nothing else going on
            for c, why in wrong.items():
                say("again: %s (%s)" % (c, why))
            tasks = []
            for c in wrong:
                if LIST[c]["tool"] != "still":
                    tasks += self.tasks([c])
            if tasks:
                got = self.batch(1, "again", tasks, [AFTER["web"], AFTER["more"], AFTER["mail"]])
                got.pop("*", None)
                self.heard("again", list(wrong), got)
            wrong, look = self.judge(self.need, self.complaints())
        return wrong, look

    def pictures(self, wrong):
        for c in wrong:                         # (what isn't right makes no picture: set aside, for a look at why)
            for mode in B:
                f = os.path.join(self.where(c), "%s-%s.png" % (c, mode))
                if os.path.exists(f):
                    os.makedirs(os.path.join(self.F, "wrong"), exist_ok=True)
                    os.replace(f, os.path.join(self.F, "wrong", os.path.basename(f)))
        t = time.time()
        if "app-files" in self.need and "app-files" not in wrong:
            self.must("the Light and Dark picture", self.tool("compose.sh"), log="images.log", G4SITE_TMP=os.path.join(WORK, "tmp"))
        self.must("the close-ups' boxes", ["python3", "-B", os.path.join(self.tools, "autobox.py")], log="images.log")
        names = []
        if self.job["only"]:
            names = list(self.need) + (["appearance"] if "app-files" in self.need else []) + (["share"] if "desktop-hero" in self.need else [])
        self.must("img/", ["nice", "-n", "10", "python3", "-B", os.path.join(self.tools, "images.py")] + names, log="images.log", G4SITE_JOBS="4")
        say("img/ made: %d s" % (time.time() - t))

    def sheets(self):
        """Every capture and every close-up, Light beside Dark, with its name: for a person's eyes."""
        from PIL import Image, ImageDraw, ImageFont
        d = os.path.join(self.F, "sheets")
        os.makedirs(d, exist_ok=True)
        for f in glob.glob(os.path.join(d, "*.jpg")):
            os.remove(f)
        font = ImageFont.truetype(os.path.join(self.root, "usr/share/fonts/inter/Inter-Regular.ttf"), 20)
        manifest = load(os.path.join(self.site, "img", "manifest.json"))
        cells = []
        for n in self.asked:
            if n.startswith("wall-") or n not in manifest:
                continue
            m = manifest[n]
            files = [os.path.join(self.site, "img", m[k].get("2x") or m[k]["1x"]) for k in B if k in m]
            cells.append((n, files))
        close = [x for x in cells if x[0].startswith("x-")]
        # (what the close-ups open when they're clicked: the whole of each capture, where the page doesn't show it anyway)
        opened = sorted({manifest[n].get("large", "") for n, _ in close})
        large = [(n, [os.path.join(self.site, "img", manifest[n][k]["2x"]) for k in B if k in manifest[n]]) for n in opened if n.startswith("large-")]
        for kind, some, (w, h), per in (("whole", [x for x in cells if x not in close], (900, 620), 3), ("close", close, (560, 350), 8),
                                        ("large", large, (900, 620), 3)):
            for i in range(0, len(some), per):
                part, across = some[i:i + per], 2 if kind == "close" else 1
                rows = -(-len(part) // across)
                sheet = Image.new("RGB", (across * (2 * w + 30) + 10, rows * (h + 40) + 10), "#d8d8dc")
                pen = ImageDraw.Draw(sheet)
                for k, (n, files) in enumerate(part):
                    x, y = 10 + (k % across) * (2 * w + 30), 10 + (k // across) * (h + 40)
                    pen.text((x, y), "%s%s" % (n, "" if len(files) == 2 else "  (Light)"), fill="#111", font=font)
                    for j, f in enumerate(files):
                        im = Image.open(f).convert("RGB")
                        im.thumbnail((w, h), Image.LANCZOS)
                        sheet.paste(im, (x + j * (w + 10), y + 28))
                sheet.save(os.path.join(d, "%s-%02d.jpg" % (kind, i // per + 1)), quality=86)
        say("%d sheets to look at" % len(os.listdir(d)))

    def whole(self):
        t = time.time()
        with open(os.path.join(WORK, "pid"), "w") as f:
            f.write(str(os.getpid()))
        signal.signal(signal.SIGTERM, lambda *_: self.stop())
        n = self.ready()
        if self.job["check"]:
            return "%d captures to take; the VM, the disc's files and its source are as they should be" % n
        self.room(3)
        errors = []

        def careful(what):
            try:
                what()
            except Failed as e:
                errors.append(str(e))
            except Exception as e:                      # (whatever it was, the other half's end is waited for)
                errors.append("%s: %r" % (what.__name__, e))
        halves = [threading.Thread(target=careful, args=(x,)) for x in (self.programs, self.samples)]
        for x in halves:
            x.start()
        for x in halves:
            x.join()
        if errors:
            raise Failed("; ".join(errors))
        self.shared()
        say("ready for the pictures: %d minutes so far" % round((time.time() - t) / 60))
        wrong, look = self.take()
        self.pictures(wrong)
        self.sheets()
        self.call(self.tool("mail-sample.sh", "stop"), log="samples.log")
        before = load(os.path.join(self.F, "result.json")) if self.job["only"] else {"failed": {}, "look": {}}
        for k, new in (("failed", wrong), ("look", look)):
            before[k] = dict({c: w for c, w in before[k].items() if c not in self.need}, **new)
        save(os.path.join(self.F, "result.json"), before)
        have = [a for a, h in asked(self.site).items() if h == "have"]
        say("%d minutes in the VM" % round((time.time() - t) / 60))
        return "%d of the page's %d pictures made" % (len(have), len(self.asked))

    def stop(self):
        """Ended from outside: every program this started, by its own process group, and each screen by its own list."""
        with self.lock:
            mine = list(self.children)
        for p in mine:
            try:
                os.killpg(p.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
        for n in range(1, 7):
            if os.path.isdir(os.path.join(WORK, "s%d" % n)):
                subprocess.run(self.tool("screens.sh", str(n), "quit"), env=self.env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for command in (AFTER["web"], AFTER["more"], AFTER["mail"]):
            subprocess.run(self.tool(*command), env=self.env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        say("VM: FAILED: stopped")
        os._exit(1)


def running():
    p = read(os.path.join(WORK, "pid")).strip()
    return int(p) if p and "final.py\0--vm\0" in read("/proc/%s/cmdline" % p) else None


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["--vm"]:
        try:
            say("VM: %s" % Run(a[1]).whole())
        except Failed as e:
            say("VM: FAILED: %s" % e)
        except Exception as e:
            import traceback
            traceback.print_exc()
            say("VM: FAILED: %r" % e)
    elif a[:1] == ["--batch"]:
        Run(a[1]).run_batch(a[2])
    elif a[:1] == ["--vm-stop"]:
        pid = running()
        print("there's no run to stop" if not pid else "stopping %d" % pid)
        if pid:
            os.kill(pid, signal.SIGTERM)
    elif a[:1] == ["--vm-clean"]:
        if running():
            sys.exit("a run is going: --stop ends it")
        subprocess.run(["bash", os.path.join(HERE, "mail-sample.sh"), "remove"], env=dict(os.environ, G4SITE_MAILSRV=MAIL))
        if os.path.isdir(WORK):
            shutil.rmtree(WORK)
            print("removed %s" % WORK)
    else:
        try:
            main(a)
        except Failed as e:
            print("FAILED: %s" % e, flush=True)
            sys.exit(1)
