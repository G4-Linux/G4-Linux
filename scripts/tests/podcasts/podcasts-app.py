#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Podcasts, run for real on a screen and a bus of its own against podcast-server.py: is it polite to feeds, does it go
on where it was, are downloads finished, limited and tidied, do bad feeds do no harm, and does it rest.

  podcasts-app.py BINARY WORKDIR      (WORKDIR/net from make-podcasts.sh; the rest of WORKDIR/run is made anew)

Needs Xvfb, dbus-daemon, gdbus, gst-inspect-1.0 and xdotool. Stops only what it started."""
import os, re, shutil, signal, socket, sqlite3, subprocess, sys, time

BIN, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
HERE = os.path.dirname(os.path.abspath(__file__))
RUN = os.path.join(WORK, "run")
NET = os.path.join(WORK, "net")
shutil.rmtree(RUN, ignore_errors=True)
for d in ("home", "runtime", "log"):
    os.makedirs(os.path.join(RUN, d), mode=0o700)
s = socket.socket()
s.bind(("127.0.0.1", 0))
PORT = s.getsockname()[1]
s.close()
WEB = f"http://127.0.0.1:{PORT}"
DATA = f"{RUN}/home/.local/share/g4linux/podcasts"
DB = f"{DATA}/podcasts.db"
env = {k: v for k, v in os.environ.items() if k in ("PATH", "LANG", "ASAN_OPTIONS", "UBSAN_OPTIONS", "GST_PLUGIN_PATH")}
env.update(HOME=f"{RUN}/home", XDG_RUNTIME_DIR=f"{RUN}/runtime", NO_AT_BRIDGE="1", G4_PODCASTS_SINK="fakesink sync=true",
           G4_PODCASTS_DIRECTORY=WEB, GSETTINGS_BACKEND="memory", TZ="Pacific/Auckland")
# (GStreamer's list of its plugins, made once and kept: a first look at them all can take minutes on a busy machine)
env["GST_REGISTRY"] = os.path.join(WORK, "gst-registry.bin")
subprocess.run(["gst-inspect-1.0", "scaletempo"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
procs, results = {}, []


def start(name, *cmd, **kw):
    log = open(f"{RUN}/log/{name}.log", "ab")
    procs[name] = subprocess.Popen(cmd, env=env, stdout=kw.get("stdout", log), stderr=log, start_new_session=True, **{k: v for k, v in kw.items() if k != "stdout"})
    return procs[name]


def end(name, sig=signal.SIGTERM):
    p = procs.pop(name, None)
    if p and p.poll() is None:
        p.send_signal(sig)
        try:
            p.wait(60)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
    return p.returncode if p else None


def ok(what, cond, more=""):
    results.append(bool(cond))
    print(("ok    " if cond else "FAIL  ") + what + (f"  ({more})" if more != "" else ""), flush=True)


def sql(q, *a):
    c = sqlite3.connect(DB, timeout=10)
    try:
        r = c.execute(q, a).fetchall()
        c.commit()
        return r
    finally:
        c.close()


def until(f, secs=45):                        # (long: the machine may be very busy)
    t = time.time() + secs
    while time.time() < t:
        try:
            v = f()
        except (sqlite3.Error, subprocess.CalledProcessError, OSError, IndexError):
            v = None
        if v:
            return v
        time.sleep(0.2)
    return None


def call(dest, path, method, *a):
    return subprocess.run(["gdbus", "call", "--session", "--timeout", "5", "--dest", dest, "--object-path", path, "--method", method, *a],
                          env=env, capture_output=True, text=True).stdout.strip()


def act(name, arg=None):
    return call("org.g4linux.Podcasts", "/org/g4linux/Podcasts", "org.gtk.Actions.Activate", name, f"[<{arg}>]" if arg else "[]", "{}")


def mpris(method, *a):
    return call("org.mpris.MediaPlayer2.g4podcasts", "/org/mpris/MediaPlayer2", f"org.mpris.MediaPlayer2.Player.{method}", *a)


def prop(name):
    r = call("org.mpris.MediaPlayer2.g4podcasts", "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties.Get", "org.mpris.MediaPlayer2.Player", name)
    return r[2:-3].strip("'") if r.startswith("(<") else r


def position():
    p = prop("Position").split()
    return int(p[-1]) / 1e6 if p else -1


def speed():
    """How fast the sound moves on: the least and the most it can be, as each reading takes a while on a busy machine
    and was made at some moment between asking and being answered. (Longer until the two are close.)"""
    a0 = time.time()
    a = position()
    a1 = time.time()
    while True:
        time.sleep(3)
        b0 = time.time()
        b = position()
        b1 = time.time()
        slow, fast = (b - a) / (b1 - a0), (b - a) / (b0 - a1)
        if fast - slow < 0.1 or b1 - a0 > 20:
            return slow, fast


def app(*a):
    start("app", BIN, *a, cwd=f"{RUN}/home")
    return until(lambda: "org.gtk" in call("org.g4linux.Podcasts", "/org/g4linux/Podcasts", "org.freedesktop.DBus.Introspectable.Introspect")
                 and prop("PlaybackStatus") in ("Playing", "Paused", "Stopped"), 90)


def refresh():
    """By hand, a minute on (even by hand a server isn't asked twice in one)"""
    sql("UPDATE shows SET checked = checked - 61")
    act("refresh")


def quit_app():
    act("close")
    p = procs.get("app")
    try:
        p.wait(15)
    except subprocess.TimeoutExpired:
        ok("it closes when asked", False)
    return end("app")


def web():
    start("web", sys.executable, "-I", f"{HERE}/podcast-server.py", NET, str(PORT))
    until(lambda: socket.create_connection(("127.0.0.1", PORT), 1))


def asked():
    r = [l.split() for l in open(f"{NET}/asked.log")]
    open(f"{NET}/asked.log", "w").close()
    return r


def wakes(secs):
    """Times any of its threads woke in that long, and the three that did most"""
    def n():
        t = {}
        for th in os.listdir(f"/proc/{procs['app'].pid}/task"):
            try:
                l = dict(x.split(":", 1) for x in open(f"/proc/{procs['app'].pid}/task/{th}/status").read().splitlines())
            except OSError:                       # (it ended just now)
                continue
            t[th] = (int(l["voluntary_ctxt_switches"]), l["Name"].strip())
        return t
    a = n()
    time.sleep(secs)
    b = n()                                       # (threads that ended meanwhile: one each)
    each = sorted(((v - a.get(th, (0,))[0], name) for th, (v, name) in b.items()), reverse=True)
    return sum(v for v, _ in each) + len(set(a) - set(b)), each[:3]


def window(name, secs=20):
    """The newest window of that name, with the keys"""
    def look():
        return subprocess.run(["xdotool", "search", "--onlyvisible", "--name", f"^{name}$"], env=env, capture_output=True, text=True).stdout.split()
    w = until(look, secs)
    if not w:
        return None
    time.sleep(0.7)
    xdo("windowfocus", "--sync", w[-1])
    return w[-1]


def xdo(*a):
    subprocess.run(["xdotool", *map(str, a)], env=env, stderr=subprocess.DEVNULL, timeout=120)
    time.sleep(0.3)


def set_conf(**k):
    f = f"{RUN}/home/.config/g4linux/podcasts.conf"
    keep = [l for l in open(f).read().split("\n") if l and l != "[Podcasts]" and l.split("=")[0].replace("-", "_") not in k]
    open(f, "w").write("\n".join(["[Podcasts]"] + keep + [f"{n.replace('_', '-')}={v}" for n, v in k.items()]) + "\n")


def newest(title):
    """That episode first in Latest Episodes, so that it's the one chosen (with the app closed)"""
    i = sql("SELECT id FROM episodes WHERE title = ?", title)[0][0]
    sql("UPDATE episodes SET published = (SELECT max(published) FROM episodes) + 60 WHERE id = ?", i)
    return i


def add(path):
    """Through the Add a Show sheet, as a person does; True if it's added within a few seconds"""
    subprocess.run([BIN, WEB + path], env=env, timeout=30, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    def sheet():
        return subprocess.run(["xdotool", "search", "--onlyvisible", "--name", "^Add a Show$"], env=env, capture_output=True, text=True).stdout.split()
    w = until(sheet)
    time.sleep(0.7)
    if not w:
        return None
    subprocess.run(["xdotool", "windowfocus", "--sync", w[-1], "key", "Return"], env=env, stderr=subprocess.DEVNULL)
    r = until(lambda: not sheet(), 8 if path != "/endless" else 45)
    if not r:
        subprocess.run(["xdotool", "windowfocus", w[-1], "key", "Escape"], env=env, stderr=subprocess.DEVNULL)
        time.sleep(0.5)
    return bool(r)


try:
    r, w = os.pipe()
    start("xvfb", "Xvfb", "-displayfd", str(w), "-screen", "0", "1024x768x24", "-nolisten", "tcp", pass_fds=(w,))
    os.close(w)
    env["DISPLAY"] = ":" + os.read(r, 20).decode().strip()
    bus = start("bus", "dbus-daemon", "--session", "--nofork", "--print-address=1", stdout=subprocess.PIPE)
    env["DBUS_SESSION_BUS_ADDRESS"] = bus.stdout.readline().decode().strip()
    open(f"{NET}/asked.log", "w").close()
    web()

    # Being polite
    ok("it starts with nothing", app())
    ok("and closes", quit_app() == 0)
    ok("without asking anyone for anything", not asked())
    for n in ("harbour", "kitchen", "orbit"):
        sql("INSERT INTO shows (url, title, added) VALUES (?, ?, ?)", f"{WEB}/feed/{n}", n, int(time.time()))
    app()
    ok("three feeds are read", until(lambda: sql("SELECT count(*) FROM shows WHERE checked > 0")[0][0] == 3))
    ok("their episodes are there", sql("SELECT count(*) FROM episodes")[0][0] == 17)
    until(lambda: len([l for l in open(f"{NET}/asked.log") if "/art/" in l]) == 3)
    a = asked()
    ok("each feed and each picture asked for once", len(a) == 6, len(a))
    act("refresh")
    time.sleep(2)
    ok("asked again within a minute: it isn't", not asked())
    refresh()
    until(lambda: open(f"{NET}/asked.log").read().count("/feed/") >= 3)
    time.sleep(1.5)
    a = asked()
    ok("asked again by hand: 304s, and no pictures", len(a) == 3 and all(l[1] == "304" for l in a), [l[1] for l in a])
    quit_app()
    app()
    time.sleep(3)
    ok("started again soon after: nothing is asked", not asked())
    n = sql("SELECT min(next_check) - max(checked) FROM shows")[0][0]
    ok("the next look is an hour away or more", n >= 3500, f"{n / 60:.0f} min")
    ok("episodes there at the start aren't called new", sql("SELECT count(*) FROM episodes WHERE came > 0")[0][0] == 0)
    call_more = subprocess.run([sys.executable, "-I", "-c", f"import urllib.request; urllib.request.urlopen('{WEB}/more')"])
    refresh()
    ok("one that came since is", until(lambda: sql("SELECT count(*) FROM episodes WHERE came > 0")[0][0] == 1))

    # At rest
    time.sleep(8)
    n, who = wakes(20)
    ok("at rest it hardly wakes", n <= 10, f"{n} in 20 s: {who}")

    # Playing, the speed, and going on where it was
    first = sql("SELECT id FROM episodes WHERE title = 'The Last Night Ferry'")[0][0]
    sql("INSERT INTO queue VALUES (1, ?)", first)
    mpris("PlayPause")
    ok("Up Next plays", until(lambda: position() > 1))
    ok("its chapters came", until(lambda: "Engine Room" in (sql("SELECT chapters FROM episodes WHERE id = ?", first)[0][0] or "")))
    mpris("SetPosition", "/org/g4linux/podcasts/none", "1")
    slow, fast = speed()
    ok("at 1x", slow < 1.15 and fast > 0.85 and fast - slow < 0.4, f"{slow:.2f} to {fast:.2f}")
    for _ in range(4):
        act("faster")
    time.sleep(1.5)
    slow, fast = speed()
    ok("at 2x", slow < 2.2 and fast > 1.8 and fast - slow < 0.4, f"{slow:.2f} to {fast:.2f}")
    act("slower"), act("slower"), act("slower"), act("slower"), act("slower")
    time.sleep(1.5)
    slow, fast = speed()
    ok("at 0.8x", slow < 0.9 and fast > 0.7 and fast - slow < 0.4, f"{slow:.2f} to {fast:.2f}")
    act("faster")
    mpris("Pause")
    time.sleep(1)
    n, who = wakes(10)
    ok("paused, it rests", n <= 10, f"{n} in 10 s: {who}")
    # (paused just after a change of speed, while GStreamer is still seeking, the sound once went on)
    went = []
    for r in range(12):
        mpris("SetPosition", "/org/g4linux/podcasts/none", "5000000")
        mpris("Play")
        time.sleep((0.2, 1, 2)[r % 3])
        for k in range(1 + r // 3 % 2):
            act(("faster", "slower")[(r + k) % 2])
        mpris("Pause")
        time.sleep(1.5)
        n, who = wakes(2)
        if n > 20:                                # (on a busy machine it may still be filling its buffer)
            time.sleep(4)
            n, who = wakes(2)
        if n > 20:
            went.append((r, who))
    ok("paused while the speed changes, it's paused", not went, went)
    act("slower"), act("slower")                  # (the rounds left it two steps up; what follows counts on 1x)
    ok("the speed is as it was", until(lambda: float(prop("Rate")) == 1.0, 10), prop("Rate"))
    was = position()
    quit_app()
    kept = sql("SELECT pos FROM episodes WHERE id = ?", first)[0][0]
    ok("where it was is kept", abs(kept - was) < 1.5, f"{was:.1f} s, kept {kept:.1f}")
    app()
    mpris("PlayPause")
    ok("and it goes on from there, a little before", until(lambda: was - 4.5 < position() < was + 4), f"{position():.1f}")
    procs["app"].kill()
    procs.pop("app").wait()
    time.sleep(0.5)
    ok("killed: the list is whole", sql("PRAGMA integrity_check")[0][0] == "ok")

    # Downloads
    app()
    asked()
    other = sql("SELECT id FROM episodes WHERE title = 'Fog Signals'")[0][0]
    sql("UPDATE episodes SET url = ? WHERE id = ?", f"{WEB}/slow/x.mp3", other)
    show = sql("SELECT show FROM episodes WHERE id = ?", other)[0][0]
    quit_app()
    sql("UPDATE episodes SET file_at = 1 WHERE show = ? AND id != ?", show, other)
    sql("UPDATE shows SET keep = 5 WHERE id = ?", show)
    app()
    refresh()
    got = until(lambda: sql("SELECT file, file_size FROM episodes WHERE id = ? AND file IS NOT NULL", other), 60)
    whole = open(f"{NET}/tone.mp3", "rb").read()
    f = got and os.path.join(f"{DATA}/downloads", os.path.basename(got[0][0]))
    log = asked()
    ok("a download the line cut goes on from where it was", got and any(l[1] == "206" and "range=bytes=" in l[3] for l in log), [l[1:4] for l in log if "/slow" in l[2]])
    ok("and is whole", f and open(f, "rb").read() == whole)
    ok("nothing half done is left", not [x for x in os.listdir(f"{DATA}/downloads") if ".part" in x], os.listdir(f"{DATA}/downloads"))
    end("web")
    sql("DELETE FROM queue")
    sql("INSERT INTO queue VALUES (1, ?)", other)
    act("next")
    ok("it plays with no network", until(lambda: "Fog Signals" in prop("Metadata") and position() > 1))
    quit_app()
    web()
    played, unplayed = [r[0] for r in sql("SELECT id FROM episodes WHERE file IS NULL LIMIT 2")]
    for i, p in ((played, 1), (unplayed, 0)):
        open(f"{DATA}/downloads/{i}.mp3", "wb").write(b"x" * 400000)
        sql("UPDATE episodes SET file = ?, file_size = 400000, file_at = 1, played = ?, played_at = 1 WHERE id = ?", f"{i}.mp3", p, i)
    app()
    ok("a played download goes after its days", until(lambda: not os.path.exists(f"{DATA}/downloads/{played}.mp3")))
    ok("one not played stays", os.path.exists(f"{DATA}/downloads/{unplayed}.mp3"))

    quit_app()

    # The space for downloads reached: 1.35 MB each, with 2 MB for them, and a feed that doesn't say how big they are
    for f in os.listdir(f"{DATA}/downloads"):
        os.unlink(f"{DATA}/downloads/{f}")
    sql("UPDATE episodes SET file = NULL, file_size = 0, file_at = 1, played = 0")
    sql("UPDATE shows SET keep = 0, next_check = ?", int(time.time()) + 9999)
    sql("DELETE FROM queue")
    size = len(whole)
    set_conf(limit_mb=2, clean_days=1, last=0, page=0)
    one = newest("Salt")
    app()
    act("view", "'latest'")
    time.sleep(3)
    act("download")
    ok("a first download fits", until(lambda: sql("SELECT file_size FROM episodes WHERE id = ?", one)[0][0] == size))
    quit_app()
    two = newest("Onions, Properly")
    app()
    act("view", "'latest'")
    time.sleep(3)
    asked()
    act("download")
    w = window("Podcasts.*", 15)
    until(lambda: any("/audio/" in l[2] for l in [x.split() for x in open(f"{NET}/asked.log")]))
    time.sleep(2)
    ok("a second is over the limit: it doesn't come", not sql("SELECT file FROM episodes WHERE id = ?", two)[0][0])
    ok("the first, not played, stays", os.listdir(f"{DATA}/downloads") == [f"{one}.mp3"], os.listdir(f"{DATA}/downloads"))
    n = len(subprocess.run(["xdotool", "search", "--onlyvisible", "--class", "Podcasts"], env=env, capture_output=True, text=True).stdout.split())
    ok("and a sheet says why", n >= 2, f"{n} windows")
    procs["app"].kill()                           # (the sheet is still up)
    procs.pop("app").wait()
    sql("UPDATE episodes SET played = 1, played_at = ? WHERE id = ?", int(time.time()), one)
    app()
    act("view", "'latest'")
    time.sleep(3)
    act("download")
    ok("once the first is played, it makes room for the second", until(lambda: sql("SELECT file_size FROM episodes WHERE id = ?", two)[0][0] == size))
    ok("and only the second is there", os.listdir(f"{DATA}/downloads") == [f"{two}.mp3"], os.listdir(f"{DATA}/downloads"))
    quit_app()

    # A length that makes no sense, for the rest of one that's part here already
    odd = newest("Fog Signals")
    was = sql("SELECT url FROM episodes WHERE id = ?", odd)[0][0]
    sql("UPDATE episodes SET url = ? WHERE id = ?", f"{WEB}/absurd/x.mp3", odd)
    set_conf(limit_mb=0)
    part = f"{DATA}/downloads/{odd}.mp3.part"
    open(part, "wb").write(b"x" * 2000)
    open(part + ".tag", "w").write(f'"tone"\n{WEB}/absurd/x.mp3\n')
    app()
    act("view", "'latest'")
    time.sleep(3)
    asked()
    act("download")
    until(lambda: "/absurd/" in open(f"{NET}/asked.log").read())
    time.sleep(4)
    n = [l[2:4] for l in asked() if "/absurd/" in l[2]]
    ok("an absurd length: refused, and asked for once", len(n) == 1 and "range=bytes=2000-" in n[0], n)
    ok("nothing of it is taken", os.path.getsize(part) == 2000 if os.path.exists(part) else True)
    procs["app"].kill()                           # (its sheet is up)
    procs.pop("app").wait()
    for f in (part, part + ".tag"):
        if os.path.exists(f):
            os.unlink(f)
    sql("UPDATE episodes SET url = ? WHERE id = ?", was, odd)

    # A list that can't be written, as on a full disk: what's to go can't be marked gone
    sql("UPDATE episodes SET played = 1, played_at = 1 WHERE id = ?", two)
    sql("CREATE TRIGGER full_disk BEFORE UPDATE OF file ON episodes BEGIN SELECT RAISE(FAIL, 'database or disk is full'); END")
    set_conf(limit_mb=2, clean_days=1)
    newest("Salt")
    app()
    act("view", "'latest'")
    time.sleep(3)
    act("download")
    time.sleep(4)
    ok("on a full disk the clean-up ends", prop("PlaybackStatus") == "Stopped")
    sheets = subprocess.run(["xdotool", "search", "--onlyvisible", "--class", "Podcasts"], env=env, capture_output=True, text=True).stdout.split()
    if len(sheets) > 1:
        xdo("windowfocus", sheets[-1], "key", "Escape")
    ok("and the app closes", quit_app() == 0)
    sql("DROP TRIGGER full_disk")
    shutil.copy(f"{NET}/tone.mp3", f"{DATA}/downloads/{two}.mp3")
    sql("UPDATE episodes SET played = 0, file = ?, file_size = ? WHERE id = ?", f"{two}.mp3", size, two)

    # The sleep timer
    three = sql("SELECT id FROM episodes WHERE title = 'Salt'")[0][0]
    sql("INSERT INTO queue VALUES (1, ?)", two)
    sql("INSERT INTO queue VALUES (2, ?)", three)
    app()
    mpris("PlayPause")
    until(lambda: position() > 1)
    act("sleep", "1")
    t = time.time()
    time.sleep(50)
    ok("asleep in a minute: at 50 s it still plays", prop("PlaybackStatus") == "Playing", prop("PlaybackStatus"))
    ok("and then it stops", until(lambda: prop("PlaybackStatus") == "Paused", 25), f"after {time.time() - t:.0f} s")
    a = position()
    time.sleep(2)
    ok("where it was", a > 45 and position() == a, f"{a:.0f} s")
    long = re.search(r"mpris:length': <int64 (\d+)", prop("Metadata"))
    long = int(long[1]) / 1e6 if long else 0
    quit_app()
    sql("UPDATE episodes SET pos = ?, played = 0 WHERE id = ?", long - 12, two)
    app()
    mpris("PlayPause")
    until(lambda: position() > long - 20)
    act("sleep", "-1")
    ok("at the end of the episode it's marked played", until(lambda: sql("SELECT played FROM episodes WHERE id = ?", two)[0][0] == 1, 40))
    time.sleep(3)
    ok("and the next doesn't begin", prop("PlaybackStatus") != "Playing" and [r[0] for r in sql("SELECT episode FROM queue")] == [three], prop("PlaybackStatus"))
    quit_app()

    # Up Next, dragged and moved by keys
    sql("DELETE FROM queue")
    ids = [r[0] for r in sql("SELECT id FROM episodes WHERE file IS NULL ORDER BY id LIMIT 4")]
    for n, i in enumerate(ids):
        sql("INSERT INTO queue VALUES (?, ?)", n, i)
    order = lambda: [r[0] for r in sql("SELECT episode FROM queue ORDER BY place")]
    app()
    act("view", "'queue'")
    main = window("Podcasts")
    time.sleep(1)
    # (rows are 52 high, the first's middle 138 down the window)
    xdo("mousemove", "--window", main, 300, 138, "mousedown", 1)
    for y in [*range(146, 262, 12), 266]:         # (past the third's middle: after it)
        xdo("mousemove", "--window", main, 300, y)
    xdo("mouseup", 1)
    want = [ids[1], ids[2], ids[0], ids[3]]
    ok("a row dragged to third is third", until(lambda: order() == want, 5), f"{ids} became {order()}")
    was = order()
    xdo("mousemove", "--window", main, 300, 138, "click", 1)
    xdo("key", "alt+Down")
    ok("Option-Down moves one down", until(lambda: order() == [was[1], was[0], *was[2:]], 5), order())
    ok("none is lost or doubled", sorted(order()) == sorted(ids))
    quit_app()

    # Scrolling moves what's on the screen and draws the rest: the same, to the pixel, as all of it drawn again
    app()
    act("view", "'latest'")
    main = window("Podcasts")
    time.sleep(2)
    def look():
        time.sleep(1)
        return subprocess.run(["import", "-window", main, "rgb:-"], env=env, capture_output=True).stdout
    top = look()
    xdo("mousemove", "--window", main, 300, 300)
    for b in (5, 5, 5, 4, 5, 4, 4, 5, 5):
        xdo("click", b)
    moved = look()
    xdo("windowunmap", "--sync", main, "windowmap", "--sync", main)
    again = look()
    ok("the wheel scrolls the list", len(top) > 1000 and moved != top)
    ok("and what's moved is as if drawn anew", moved == again, sum(a != b for a, b in zip(moved, again)))
    quit_app()

    # Pictures in the notes
    newest("The Last Night Ferry")
    app()
    asked()
    act("view", "'latest'")
    main = window("Podcasts")
    time.sleep(2)
    ok("a note's pictures aren't fetched by themselves", not asked())
    xdo("mousemove", "--window", main, 886, 229, "click", 1)
    until(lambda: "/art/" in open(f"{NET}/asked.log").read(), 8)
    time.sleep(1.5)
    a = [l[2] for l in asked()]
    ok("asked to, it's fetched once, and the hidden one never is", a == ["/art/harbour.png"], a)
    subprocess.run(["import", "-window", "root", f"{RUN}/log/pictures.png"], env=env, stderr=subprocess.DEVNULL)
    quit_app()

    # Lists out and in. (Nothing is typed in GTK's file dialogs: their field for a path loses keys on a busy machine, and
    # complains in the log, with any program. Export takes the name and the folder it's offered.)
    out = f"{RUN}/home/Podcasts.opml"
    app()
    act("export")
    window("Export Shows")
    xdo("key", "Return")
    ok("the list is exported", until(lambda: os.path.getsize(out) > 0))
    text = open(out).read() if os.path.exists(out) else ""
    ok("with every show", text.count("<outline ") == sql("SELECT count(*) FROM shows")[0][0], text.count("<outline "))
    act("import")
    d = window("Import Shows")
    ok("the dialog to import comes", d)
    xdo("key", "Escape")
    ok("and goes", until(lambda: d not in subprocess.run(["xdotool", "search", "--onlyvisible", "--name", "^Import Shows$"], env=env,
                                                         capture_output=True, text=True).stdout.split()))
    quit_app()
    urls = {r[0] for r in sql("SELECT url FROM shows")}
    sql("DELETE FROM episodes WHERE show = (SELECT max(id) FROM shows)")
    sql("DELETE FROM shows WHERE id = (SELECT max(id) FROM shows)")
    app()
    main = window("Podcasts")
    subprocess.run([BIN, out], env=env, timeout=60, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    visible = lambda: set(subprocess.run(["xdotool", "search", "--onlyvisible", "--class", "Podcasts"], env=env, capture_output=True, text=True).stdout.split())
    asks = until(lambda: visible() - {main})
    ok("opening a list asks first", asks and {r[0] for r in sql("SELECT url FROM shows")} != urls)
    for w in asks or ():
        xdo("windowfocus", "--sync", w, "key", "Return")
    ok("and imported: the one missing is back, the others aren't doubled", until(lambda: {r[0] for r in sql("SELECT url FROM shows")} == urls))
    ok("its episodes too", until(lambda: sql("SELECT min(n) FROM (SELECT (SELECT count(*) FROM episodes WHERE show = shows.id) n FROM shows)")[0][0] > 0))
    quit_app()

    # With no directory to search
    env["G4_PODCASTS_DIRECTORY"] = ""
    app()
    r = subprocess.run(["gdbus", "call", "--session", "--dest", "org.g4linux.Podcasts", "--object-path", "/org/g4linux/Podcasts/menus/menubar", "--method",
                        "org.gtk.Menus.Start", "[0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20]"], env=env, capture_output=True, text=True).stdout
    ok("with the search turned off, no menu speaks of it", "Up Next" in r and "Find Shows" not in r)
    act("view", "'find'")
    time.sleep(0.5)
    subprocess.run(["import", "-window", "root", f"{RUN}/log/nosearch.png"], env=env, stderr=subprocess.DEVNULL)
    env["G4_PODCASTS_DIRECTORY"] = WEB
    quit_app()
    app()

    # Artwork that didn't come the first time, and one that's no picture (with the feeds read since the server began
    # again, so that they don't put the right address back)
    asked()
    refresh()
    until(lambda: open(f"{NET}/asked.log").read().count("/feed/") >= 3)
    time.sleep(3)
    quit_app()
    (a, _), (b, _) = sql("SELECT id, title FROM shows WHERE art IS NOT NULL ORDER BY id LIMIT 2")
    cache = f"{RUN}/home/.cache/g4linux/podcasts/art"
    for d in os.listdir(cache):
        for i in (a, b):
            if os.path.exists(f"{cache}/{d}/{i}.jpg"):
                os.unlink(f"{cache}/{d}/{i}.jpg")
    sql("UPDATE shows SET art = ? WHERE id = ?", f"{WEB}/pixel.gif", b)
    app()
    asked()
    refresh()
    ok("artwork that's missing is asked for again with its show", until(lambda: all(os.path.exists(f"{cache}/{d}/{a}.jpg") for d in os.listdir(cache))))
    ok("one that can't be used is given up", until(lambda: sql("SELECT art FROM shows WHERE id = ?", b)[0][0] is None))
    refresh()
    time.sleep(3)
    n = [l[1:3] for l in asked()]
    ok("and asked for only once", [x[1] for x in n].count("/pixel.gif") == 1, n)

    # Feeds that misbehave
    before = sql("SELECT count(*) FROM shows")[0][0]
    for path, what in (("/round", "one that goes round"), ("/tofile", "one that points at a file"), ("/page", "a page with no feed"),
                       ("/missing", "one that isn't there"), ("/endless", "one without an end")):
        ok(f"{what} isn't added", add(path) is False and procs["app"].poll() is None)
    e = [l for l in asked() if "ENDLESS" in l]
    ok("and it stops reading that one", e and int(e[0][2].split("=")[1]) < 40 << 20, e and e[0][2])
    ok("no more shows than there were", sql("SELECT count(*) FROM shows")[0][0] == before)
    ok("a show by its website's address", add("/show/night") and sql("SELECT url FROM shows WHERE title = 'Night Shift'")[0][0] == f"{WEB}/feed/night")
    ok("one that has moved, by its new address", add("/moved") and sql("SELECT count(*) FROM shows")[0][0] == before + 1, "had already")
    quit_app()
    ids = [r[0] for r in sql("SELECT id FROM shows ORDER BY id LIMIT 3")]
    for i, path in zip(ids, ("/gone", "/busy", "/newguids")):
        sql("UPDATE shows SET url = ?, etag = NULL, modified = NULL, next_check = 0 WHERE id = ?", WEB + path, i)
    app()
    t = time.time()
    ok("gone: not asked again", until(lambda: sql("SELECT ended FROM shows WHERE id = ?", ids[0])[0][0]))
    ok("busy: not before it says", until(lambda: sql("SELECT next_check FROM shows WHERE id = ?", ids[1])[0][0] - t > 7000))
    ok("their episodes are still there", sql("SELECT count(*) FROM episodes WHERE show IN (?, ?)", ids[0], ids[1])[0][0] > 10)
    asked()
    for i in range(3):
        refresh()
        until(lambda: open(f"{NET}/asked.log").read().count("/newguids") > i)
        time.sleep(1)
    n = sql("SELECT count(*) FROM episodes WHERE show = ?", ids[2])[0][0]
    ok("new names each time: not the same episodes over and over", n == 4 + 3, f"{n} kept")
    ok("still running, and closes well", procs["app"].poll() is None and quit_app() == 0)
    bad = [l for l in open(f"{RUN}/log/app.log", errors="replace") if any(x in l for x in ("Sanitizer", "runtime error", "CRITICAL", "WARNING"))]
    ok("no sanitizer, GTK or GLib complaints", not bad, bad[:3])
finally:
    for n in ("app", "web", "bus", "xvfb"):
        end(n)
print(f"podcasts-app: {sum(results)} passed, {len(results) - sum(results)} failed")
sys.exit(not all(results))
