#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Audacity's projects, from and for other computers. An .aup3 project is a database whose sound,
# summaries, names and numbers are little-endian; Audacity's own code for big-endian computers
# swapped the whole numbers only (overlay/media-sound/audacity has the patch for the rest).
#
#   audacity-projects.py AUDACITY [PROJECT]     PROJECT was made by a little-endian computer
#   audacity-projects.py AUDACITY --make FILE   ... and this makes it, there
#
# Imports two sounds, names and mixes their tracks, saves; reads the file byte by byte, without
# Audacity, as a little-endian computer would; opens it again in a new Audacity and compares what
# that shows and exports. Then the same with PROJECT. Needs a display, and Audacity's
# mod-script-pipe. (audacity-projects.sh runs it in the emulated G4.)
import array, glob, json, math, os, re, select, shutil, sqlite3, struct, subprocess, sys, tempfile, time

RATE = 44100
# Names with letters beyond ASCII and beyond 16 bits; more than 65,536 samples, for the second summary.
TRACKS = [
    {"name": "Klöße 音 𝄞", "file": "whole.wav", "width": 2, "n": 150000, "volume": -6.0, "pan": 50.0},
    {"name": "Broken numbers", "file": "float.wav", "width": 4, "n": 70001, "volume": 3.0, "pan": -25.0},
]
TITLE = "A title from elsewhere"
INT16, FLOAT = 0x00020001, 0x0004000F
passed = failed = 0


def check(what, good, more=""):
    global passed, failed
    if good:
        passed += 1
        print("PASS", what)
    else:
        failed += 1
        print("FAIL", what, more)
    sys.stdout.flush()
    return good


def sound(track):
    """The samples, -1 to 1: no two bytes of one alike for long, so that swapped ones can't pass"""
    if track["width"] == 2:
        return [((i * 37) % 30011 - 15005) / 32768 for i in range(track["n"])]
    return [struct.unpack("<f", struct.pack("<f", 0.7 * math.sin(i * 0.013) * math.cos(i * 0.0007)))[0]
            for i in range(track["n"])]


def write_wav(path, track):
    n, w = track["n"], track["width"]
    if w == 2:
        data = struct.pack("<%dh" % n, *(round(s * 32768) for s in sound(track)))
    else:
        data = struct.pack("<%df" % n, *sound(track))
    # with a title, as an ID3 tag in a chunk of its own after the sound
    text = b"\0" + TITLE.encode()
    frame = b"TIT2" + struct.pack(">IH", len(text), 0) + text
    tag = b"ID3\3\0\0" + bytes((0, 0, len(frame) >> 7, len(frame) & 127)) + frame
    tag += b"\0" * (len(tag) % 2)
    body = (b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1 if w == 2 else 3, 1, RATE, RATE * w, w, w * 8)
            + b"data" + struct.pack("<I", len(data)) + data + b"id3 " + struct.pack("<I", len(tag)) + tag)
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", len(body)) + body)


def read_wav(path):
    """An exported sound's samples, -1 to 1 (one channel, 16-bit)"""
    d = open(path, "rb").read()
    at, fmt = 12, None
    while at + 8 <= len(d):
        kind, size = d[at:at + 4], struct.unpack("<I", d[at + 4:at + 8])[0]
        if kind == b"fmt ":
            fmt = struct.unpack("<HHIIHH", d[at + 8:at + 24])
        elif kind == b"data":
            assert fmt[1] == 1 and fmt[5] == 16, fmt
            body = d[at + 8:at + 8 + size]
            return [s / 32768 for s in struct.unpack("<%dh" % (len(body) // 2), body)]
        at += 8 + size + size % 2
    raise ValueError("no sound in " + path)


def wav_wrong(path):
    """An exported file's lengths, as a little-endian computer reads them, and the title it should have kept"""
    d, at, title = open(path, "rb").read(), 12, False
    if struct.unpack("<I", d[4:8])[0] != len(d) - 8:
        return "says it has %d bytes, and has %d" % (struct.unpack("<I", d[4:8])[0] + 8, len(d))
    while at + 8 <= len(d):
        kind, size = d[at:at + 4], struct.unpack("<I", d[at + 4:at + 8])[0]
        if kind.lower() == b"id3 ":
            title = TITLE.encode() in d[at + 8:at + 8 + size].replace(b"\0", b"")
        at += 8 + size + size % 2
    return "" if at in (len(d), len(d) + 1) and title else "its parts end at %d of %d; title: %s" % (at, len(d), title)


class Audacity:
    """One Audacity, with settings of its own, told what to do through mod-script-pipe"""

    def __init__(self, program, folder):
        self.home = tempfile.mkdtemp(dir=folder)
        # the module, from where the program is (/usr/bin, or an unpacked AppImage's)
        prefix = os.path.dirname(os.path.dirname(os.path.realpath(program)))
        found = [m for d in ("lib", "lib64", "lib/*") for m in glob.glob(os.path.join(prefix, d, "audacity/modules/mod-script-pipe.so"))]
        if not found:
            sys.exit("SKIPPED, nothing tested: no mod-script-pipe under " + prefix)
        # (a module is only loaded unasked if its date is the one in the settings)
        when = time.strftime("%Y-%m-%dT%H:%M:%S", time.localtime(int(os.stat(found[0]).st_mtime)))
        conf = os.path.join(self.home, "config", "audacity")
        os.makedirs(conf)
        with open(os.path.join(conf, "audacity.cfg"), "w") as f:
            f.write("NewPrefsInitialized=1\n[Version]\nMajor=99\nMinor=0\nMicro=0\n[GUI]\nShowSplashScreen=0\n"
                    "[Update]\nUpdateNoticeShown=1\nDefaultUpdatesChecking=0\n"
                    "[SamplingRate]\nDefaultProjectSampleFormatChoice=Format16Bit\nDefaultProjectSampleRate=%d\n"
                    "[Quality]\nDitherAlgorithmChoice=None\nHQDitherAlgorithmChoice=None\n"
                    "[Module]\nmod-script-pipe=1\n[ModuleDateTime]\nmod-script-pipe=%s\n" % (RATE, when))
        env = dict(os.environ, HOME=self.home, NO_AT_BRIDGE="1", LC_ALL="C.UTF-8")
        for name in ("CONFIG", "DATA", "CACHE", "STATE"):
            env["XDG_%s_HOME" % name] = os.path.join(self.home, name.lower())
        ends = ["/tmp/audacity_script_pipe.%s.%d" % (e, os.getuid()) for e in ("to", "from")]
        for e in ends:
            if os.path.exists(e):
                os.unlink(e)
        self.log = open(os.path.join(self.home, "log"), "w")
        self.run = subprocess.Popen([program], env=env, stdout=self.log, stderr=self.log, stdin=subprocess.DEVNULL)
        for _ in range(600):
            if all(os.path.exists(e) for e in ends) or self.run.poll() is not None:
                break
            time.sleep(1)
        else:
            self.kill()
        if self.run.poll() is not None:
            sys.exit("FAIL Audacity didn't start: see " + self.log.name)
        self.to = open(ends[0], "w", encoding="utf-8")
        self.answers = os.open(ends[1], os.O_RDONLY)
        # Told something while it's still starting, it can crash (its scripts run on a thread of their own).
        # Even then the first command may get only an empty line.
        self.settle()
        for _ in range(60):
            self.to.write("Help: Command=Help\n")
            self.to.flush()
            said, wait = b"", 600
            while select.select([self.answers], [], [], wait)[0]:
                some = os.read(self.answers, 65536)
                if not some:
                    break
                said, wait = said + some, 3
            if b"finished: OK" in said:
                return
            time.sleep(1)
        self.kill()
        sys.exit("FAIL Audacity doesn't do as it's told: see " + self.log.name)

    def settle(self):
        """Until it has had little to do for five seconds (idle, an emulated one takes a fifth of a processor)"""
        def ticks():
            with open("/proc/%d/stat" % self.run.pid) as f:
                return sum(map(int, f.read().rsplit(")", 1)[1].split()[11:13]))
        still, last, end = 0, ticks(), time.time() + 900
        while still < 5 and time.time() < end:
            time.sleep(1)
            now = ticks()
            still, last = still + 1 if now - last < 40 else 0, now

    def kill(self):
        self.run.kill()
        self.run.wait()

    def do(self, command, wait=600):
        """What it answers; it ends with "BatchCommand finished: OK" and an empty line"""
        self.to.write(command + "\n")
        self.to.flush()
        said, end = b"", time.time() + wait
        while not re.search(rb"BatchCommand finished: .*\n\s*\n", said):
            if not select.select([self.answers], [], [], max(0, end - time.time()))[0]:
                self.kill()
                sys.exit("FAIL no answer to %s; so far: %r" % (command, said))
            some = os.read(self.answers, 65536)
            if not some:
                sys.exit("FAIL Audacity is gone after %s: see %s" % (command, self.log.name))
            said += some
        said = said.decode("utf-8", "replace")
        if "finished: OK" not in said:
            print("     |", command, "->", said.strip())
        return said

    def tracks(self):
        said = self.do("GetInfo: Type=Tracks Format=JSON")
        return [t for t in json.loads(said[said.index("["):said.rindex("]") + 1]) if t.get("kind") == "wave"]

    def quit(self):
        """Told to by a script, Audacity 3.7 can crash as its last window goes (its menus are told of a change
        once more; so on a PC, too), with a report in a window of its own: said, but no failure of a project"""
        self.settle()
        self.to.write("Exit:\n")
        self.to.flush()
        try:
            self.run.wait(180)
        except subprocess.TimeoutExpired:
            self.kill()
        if self.run.returncode != 0:
            print("     | Audacity didn't end by itself once told to")


def make(program, folder, project):
    a = Audacity(program, folder)
    for i, t in enumerate(TRACKS):
        wav = os.path.join(folder, t["file"])
        write_wav(wav, t)
        a.do('Import2: Filename="%s"' % wav)
        a.do("SelectTracks: Track=%d TrackCount=1 Mode=Set" % i)
        a.do('SetTrackStatus: Name="%s"' % t["name"])
        a.do("SetTrackAudio: Volume=%g Pan=%g" % (t["volume"], t["pan"]))
    a.do('SaveProject2: Filename="%s"' % project)
    a.quit()


def document(dictionary, doc):
    """The project's own XML, from its binary form: [(tag, {attribute: value})]. Everything in it is
    read as little-endian, whatever this computer is"""
    d, at, names, size, tags = dictionary + doc, 0, {}, 0, []

    def take(fmt):
        nonlocal at
        v = struct.unpack_from("<" + fmt, d, at)
        at += struct.calcsize("<" + fmt)
        return v[0]

    def text(n):
        nonlocal at
        s = d[at:at + n]
        at += n
        return s.decode({1: "utf-8", 2: "utf-16-le", 4: "utf-32-le"}[size])

    while at < len(d):
        kind = take("B")
        if kind == 0:                                     # the size of a character
            size = take("B")
        elif kind == 15:
            i = take("H")
            names[i] = text(take("H"))
        elif kind == 1:
            tags.append((names[take("H")], {}))
        elif kind == 2:
            take("H")
        elif kind in (11, 12):                            # text, and the XML's first lines
            text(take("i"))
        elif kind in (13, 14):
            raise ValueError("a dictionary inside a dictionary")
        else:
            name = names[take("H")]
            if kind == 3:
                value = text(take("i"))
            elif kind in (9, 10):
                value = take("f" if kind == 9 else "d")
                take("i")                                 # its digits
            else:
                value = take({4: "i", 5: "B", 6: "i", 7: "q", 8: "I"}[kind])
            tags[-1][1][name] = value
    return tags


def same(got, want, by):
    if len(got) != len(want):
        return "%d of them, not %d" % (len(got), len(want))
    for i, (g, w) in enumerate(zip(got, want)):
        if not abs(g - w) <= by:                          # (so that "not a number" is a difference too)
            return "number %d is %r, not %r" % (i, g, w)
    return ""


def look_inside(what, project):
    """The file, read without Audacity"""
    db = sqlite3.connect("file:%s?mode=ro" % project, uri=True)
    dictionary, doc = db.execute("SELECT dict, doc FROM project WHERE id = 1").fetchone()
    try:
        tags = document(bytes(dictionary), bytes(doc))
    except (KeyError, ValueError, struct.error, IndexError) as e:
        check(what + ": its document is little-endian", False, repr(e))
        return
    tracks, blocks = [], []
    for tag, values in tags:
        if tag == "wavetrack":
            tracks.append(values)
            blocks.append([])
        elif tag == "waveblock":
            blocks[-1].append(values["blockid"])
    if not check(what + ": both tracks are in it", len(tracks) == len(TRACKS), str(tags)[:300]):
        return
    for t, values, ids in zip(TRACKS, tracks, blocks):
        n = "%s: %s" % (what, t["name"])
        check(n + ", its name", values["name"] == t["name"], repr(values["name"]))
        gain = values.get("gain", values.get("volume"))
        check(n + ", its rate, volume and side", abs(values["rate"] - RATE) < 1e-6
              and abs(gain - 10 ** (t["volume"] / 20)) < 1e-4 and abs(values["pan"] - t["pan"] / 100) < 1e-4, str(values))
        got, wrong = [], ""
        for i in ids:
            form, low, high, loud, small, large, samples = db.execute(
                "SELECT sampleformat, summin, summax, sumrms, summary256, summary64k, samples FROM sampleblocks WHERE blockid = ?", (i,)).fetchone()
            if form != (INT16 if t["width"] == 2 else FLOAT):
                wrong = wrong or "sample format %#x" % form
                break
            s = [v / 32768 for v in struct.unpack("<%dh" % (len(samples) // 2), samples)] if form == INT16 \
                else list(struct.unpack("<%df" % (len(samples) // 4), samples))
            got += s
            for data, step in ((small, 256), (large, 65536)):
                sums = struct.unpack("<%df" % (len(data) // 4), data)
                for k in range((len(s) + step - 1) // step):
                    part = s[k * step:(k + 1) * step]
                    want = (min(part), max(part), math.sqrt(sum(v * v for v in part) / len(part)))
                    # (the larger one's loudness is worked out from the smaller's, a last short one's weighed otherwise)
                    if same(sums[3 * k:3 * k + 3], want, 1e-3 if step == 256 or len(part) == step else 0.05):
                        wrong = wrong or "block %d, summary of %d, number %d: %r, not %r" % (i, step, k, sums[3 * k:3 * k + 3], want)
            if abs(low - min(s)) > 1e-4 or abs(high - max(s)) > 1e-4:
                wrong = wrong or "block %d: from %r to %r, not %r to %r" % (i, low, high, min(s), max(s))
        check(n + ", its sound", not same(got, sound(t), 0 if t["width"] == 2 else 1e-7), same(got, sound(t), 0 if t["width"] == 2 else 1e-7))
        check(n + ", its summaries", not wrong, wrong)
    db.close()


def open_again(what, program, folder, project):
    """In a new Audacity: what it shows, and each track's sound as exported"""
    a = Audacity(program, folder)
    a.do('OpenProject2: Filename="%s"' % project)
    shown = a.tracks()
    if not check(what + ": opens, with both tracks", len(shown) == len(TRACKS), str(shown)):
        a.quit()
        return
    for i, (t, s) in enumerate(zip(TRACKS, shown)):
        n = "%s: %s" % (what, t["name"])
        check(n + ", shown as it was", s["name"] == t["name"] and abs(s["pan"] - t["pan"] / 100) < 1e-3
              and abs(s["volume"] - 10 ** (t["volume"] / 20)) < 1e-3 and abs(s["end"] - t["n"] / RATE) < 1e-3, str(s))
    # (each by itself, at its own loudness, in the middle)
    for i, t in enumerate(TRACKS):
        a.do("SelectTracks: Track=%d TrackCount=1 Mode=Set" % (1 - i))
        a.do("SetTrackAudio: Mute=1")
        a.do("SelectTracks: Track=%d TrackCount=1 Mode=Set" % i)
        a.do("SetTrackAudio: Volume=0 Pan=0 Mute=0")
        a.do("SelectTime: Start=0 End=%.9f RelativeTo=ProjectStart" % (t["n"] / RATE))
        out = os.path.join(folder, "out-%d.wav" % i)
        if os.path.exists(out):
            os.unlink(out)
        a.do('Export2: Filename="%s" NumChannels=1' % out)
        try:
            wrong = same(read_wav(out), sound(t), 1.01 / 32768)
        except (OSError, ValueError, AssertionError, struct.error) as e:
            wrong = repr(e)
        check("%s: %s, exported as it was" % (what, t["name"]), not wrong, wrong)
        if what == "Saved" and os.path.exists(out):       # (that project is from sounds with a title)
            wrong = wav_wrong(out)
            check("%s: %s, a sound file as others expect it" % (what, t["name"]), not wrong, wrong)
    shot = os.environ.get("G4_SHOTS")
    if shot and shutil.which("import"):
        subprocess.run(["import", "-window", "root", os.path.join(shot, what.split()[0].lower() + ".png")])
    # Without saving: the question about it stays open, so it's told to go
    a.kill()


def main():
    if len(sys.argv) < 2:
        sys.exit("audacity-projects.py AUDACITY [PROJECT | --make FILE]")
    program = shutil.which(sys.argv[1]) or sys.exit("SKIPPED, nothing tested: no " + sys.argv[1])
    folder = tempfile.mkdtemp(prefix="g4-audacity-")
    if len(sys.argv) == 4 and sys.argv[2] == "--make":
        if sys.byteorder != "little":
            sys.exit("--make is for a little-endian computer")
        make(program, folder, os.path.abspath(sys.argv[3]))
        look_inside("Made", os.path.abspath(sys.argv[3]))
    else:
        mine = os.path.join(folder, "saved.aup3")
        make(program, folder, mine)
        check("Saved: a file, with nothing left beside it", os.path.exists(mine) and not os.path.exists(mine + "-wal"))
        look_inside("Saved", mine)
        open_again("Saved", program, folder, mine)
        if len(sys.argv) > 2:
            theirs = os.path.join(folder, "theirs.aup3")
            shutil.copyfile(sys.argv[2], theirs)
            look_inside("Theirs", theirs)
            open_again("Theirs", program, folder, theirs)
        else:
            print("NOT TESTED: a project from a little-endian computer (none given)")
    print("%d passed, %d failed" % (passed, failed))
    if failed:
        print("kept:", folder)
        sys.exit(1)
    shutil.rmtree(folder)


main()
