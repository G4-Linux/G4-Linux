#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Podcasts, run for real on a screen and a bus of its own against podcast-server.py: is it polite to feeds, does it go
on where it was, are downloads finished, limited and tidied, do bad feeds do no harm, and does it rest.

  podcasts-app.py BINARY WORKDIR      (WORKDIR/net from make-podcasts.sh; the rest of WORKDIR/run is made anew)

Needs Xvfb, dbus-daemon, gdbus, gst-inspect-1.0 and xdotool. Stops only what it started."""
import os, shutil, signal, socket, sqlite3, subprocess, sys, time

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
            p.wait(15)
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


def until(f, secs=15):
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
    return r[2:-3] if r.startswith("(<") else r


def position():
    p = prop("Position").split()
    return int(p[-1]) / 1e6 if p else -1


def app(*a):
    start("app", BIN, *a)
    return until(lambda: "org.gtk" in call("org.g4linux.Podcasts", "/org/g4linux/Podcasts", "org.freedesktop.DBus.Introspectable.Introspect"), 90)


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
    """Times any of its threads woke in that long"""
    def n():
        t = 0
        t = {}
        for th in os.listdir(f"/proc/{procs['app'].pid}/task"):
            for l in open(f"/proc/{procs['app'].pid}/task/{th}/status"):
                if l.startswith("voluntary"):
                    t[th] = int(l.split()[1])
        return t
    a = n()
    time.sleep(secs)
    b = n()                                       # (threads that ended meanwhile: one each)
    return sum(v - a.get(th, 0) for th, v in b.items()) + len(set(a) - set(b))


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
    time.sleep(3)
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
    n = wakes(20)
    ok("at rest it hardly wakes", n <= 10, f"{n} in 20 s")

    # Playing, the speed, and going on where it was
    first = sql("SELECT id FROM episodes WHERE title = 'The Last Night Ferry'")[0][0]
    sql("INSERT INTO queue VALUES (1, ?)", first)
    mpris("PlayPause")
    ok("Up Next plays", until(lambda: position() > 1))
    ok("its chapters came", until(lambda: "Engine Room" in (sql("SELECT chapters FROM episodes WHERE id = ?", first)[0][0] or "")))
    mpris("SetPosition", "/org/g4linux/podcasts/none", "1")
    a, t = position(), time.time()
    time.sleep(4)
    v = (position() - a) / (time.time() - t)
    ok("at 1x", 0.85 < v < 1.15, f"{v:.2f}")
    for _ in range(4):
        act("faster")
    time.sleep(1.5)
    a, t = position(), time.time()
    time.sleep(4)
    v = (position() - a) / (time.time() - t)
    ok("at 2x", 1.8 < v < 2.2, f"{v:.2f}")
    act("slower"), act("slower"), act("slower"), act("slower"), act("slower")
    time.sleep(1.5)
    a, t = position(), time.time()
    time.sleep(4)
    v = (position() - a) / (time.time() - t)
    ok("at 0.8x", 0.7 < v < 0.9, f"{v:.2f}")
    act("faster")
    mpris("Pause")
    time.sleep(1)
    n = wakes(10)
    ok("paused, it rests", n <= 10, f"{n} in 10 s")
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
    for _ in range(3):
        refresh()
        time.sleep(1.5)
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
