#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Tabs in the background load one after another, and go to sleep when memory gets short (browser/tabsleep.h).
A Browser that takes the memory from a file of this test's, on a virtual screen, with real keys and clicks. The pages
tell this program every half second that they're alive, and where they're scrolled to. Run in the build VM:

  browser-tabs-sleep.py [PART...]        PART: order stuck busy link wait sleep talk form leave words together sound
                                         video camera download close off away full disk restless; none: all of them (10 minutes)
away, full, disk and restless are about tabs that are put away instead (browser/putaway.h). This machine's swap stays out of it:
what the kernel would say is in files of this test's, and the pages' processes write there how much they'd have moved. That it
really goes out, and comes back unchanged, is browser-putaway.sh's business.
Needs xvfb-run, xdotool, a compiler, WebKitGTK's files, and gst-launch-1.0 for the video.
"""
import base64, http.server, os, shutil, subprocess, sys, tempfile, threading, time, urllib.parse
sys.dont_write_bytecode = True
if not os.environ.get("TABS_SCREEN"):
    os.environ["TABS_SCREEN"] = "1"
    os.execvp("xvfb-run", ["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, __file__, *sys.argv[1:]])
src = os.path.dirname(os.path.abspath(__file__)) + "/../../browser"
T = tempfile.mkdtemp(prefix="tabs-sleep-", dir=os.environ.get("TMPDIR", "/var/tmp")); bad = 0
seen, place, loads, asked, sent, said, posts = {}, {}, {}, {}, {}, {}, []
go_on = threading.Event()
WAV = b"RIFF\x24\x77\x01\0WAVEfmt \x10\0\0\0\1\0\1\0\x40\x1f\0\0\x40\x1f\0\0\1\0\x08\0data\0\x77\x01\0" + bytes(128 + (i // 20 % 2) * 60 for i in range(96000))
# what's in a page besides its name, and what a click on it does
INSIDE = {"link": "<a href=/behind style='position:fixed;inset:0'>behind</a>", "form": "<input value='as it was' oninput='tell(value)'>", "clean-form": "<input value='as it was'>",
          "sound": "<audio id=m src=/sound.wav loop></audio>", "video": "<video id=m src=/film.webm loop muted width=64></video>",
          "send": "<form id=f method=post action=/sent><input name=a value=b></form>",
          "send-on": "<form id=f method=post action=/sent-on><input name=a value=b></form>"}
PLAY = "m.play().then(function () { tell('plays') }, function (e) { tell(e.name + ' ' + e.message) })"
CLICK = {"parent": "window.open('/child', 'child')", "getter": "location = '/file'", "sound": PLAY, "video": PLAY,
         "send": "f.submit()", "send-on": "f.submit()", "fails": "location = 'http://127.0.0.1:1/'", "asks": "onbeforeunload = function () { return 'Leave?' }",
         "camera": "try { navigator.mediaDevices.getUserMedia({video: true, audio: true}).then(function () { tell('given') }, function (e) { tell('refused ' + e.name) }) } catch (e) { tell('has none') }"}


class H(http.server.BaseHTTPRequestHandler):
    def answer(s, body, kind="text/html", *more):
        s.send_response(200); s.send_header("Content-Type", kind); s.send_header("Content-Length", str(len(body)))
        for name, value in more: s.send_header(name, value)
        s.end_headers(); s.wfile.write(body)

    def page(s, name):
        s.answer(("<!DOCTYPE html><meta charset=utf-8><title>page %s</title><h1>%s</h1>%s<div style='height:6000px'>long</div><script>"
                  "function tell(what) { fetch('/tell?%s&' + encodeURIComponent(what)) } setInterval(function () { fetch('/say?%s&' + scrollY) }, 500);"
                  "document.addEventListener('click', function () { %s });%s</script>" % (
                      name, name, INSIDE.get(name, ""), name, name, CLICK.get(name, ""),
                      "var n = 0; setInterval(function () { document.title = 'page talker (' + ++n + ')' }, 3000)" if name == "talker" else "")).encode(),
                 "text/html", ("Cache-Control", "max-age=600"))

    def do_POST(s):
        posts.append(s.path); s.rfile.read(int(s.headers["Content-Length"]))
        if s.path == "/sent": return s.page("sent")
        s.send_response(302); s.send_header("Location", "/sent-on"); s.send_header("Content-Length", "0"); s.end_headers()     # to the same address, as many sites do

    def do_GET(s):
        name, _, rest = s.path[1:].partition("?")
        if name == "say":
            page, y = rest.split("&"); seen[page] = time.time(); place[page] = float(y); return s.answer(b"")
        if name == "tell":
            page, what = rest.split("&"); said[page] = urllib.parse.unquote(what); return s.answer(b"")
        if name in ("sound.wav", "film.webm"):
            body = WAV if name == "sound.wav" else open(T + "/film.webm", "rb").read(); a = 0; r = s.headers.get("Range")
            if not r: return s.answer(body, "audio/wav" if name == "sound.wav" else "video/webm", ("Accept-Ranges", "bytes"))
            a, _, b = r[6:].partition("-"); a = int(a); b = int(b or len(body) - 1)
            s.send_response(206); s.send_header("Content-Type", "audio/wav" if name == "sound.wav" else "video/webm"); s.send_header("Content-Range", "bytes %d-%d/%d" % (a, b, len(body)))
            s.send_header("Content-Length", str(b + 1 - a)); s.end_headers(); return s.wfile.write(body[a:b + 1])
        if name == "file":     # a download that takes as long as the test says
            s.send_response(200); s.send_header("Content-Type", "application/octet-stream"); s.send_header("Content-Length", "4000"); s.end_headers()
            s.wfile.write(b"x" * 2000); s.wfile.flush(); go_on.wait(120); return s.wfile.write(b"x" * 2000)
        loads[name] = loads.get(name, 0) + 1; asked[name] = time.time()
        if name.startswith("slow"): time.sleep(3)
        if name == "stuck":
            s.send_response(200); s.send_header("Content-Type", "text/html"); s.send_header("Content-Length", "9000"); s.end_headers()
            s.wfile.write(b"<title>page stuck</title>it begins, and no more comes" + b" " * 2000); s.wfile.flush(); go_on.wait(120); return
        s.page(name); sent[name] = time.time()

    def log_message(s, *a): pass


def ok(good, what):
    global bad
    print(("ok: " if good else "BAD: ") + what, flush=True); bad += not good


def memory(left, total=499):
    with open(T + "/new", "w") as f: f.write("MemTotal:         %d kB\nMemFree:            9000 kB\nMemAvailable:     %d kB\n" % (total * 1000, left * 1000))
    os.rename(T + "/new", T + "/meminfo")


def quiet(share): global idle_share; idle_share = share     # how much of its time the processor of the pretended Mac has nothing to do


def stat():
    n = idle = 0
    while True:
        n += 100; idle += int(100 * idle_share)
        with open(T + "/stat.new", "w") as f: f.write("cpu  %d 0 0 %d 0 0 0 0 0 0\n" % (n - idle, idle))
        os.rename(T + "/stat.new", T + "/stat"); time.sleep(.3)


def alive(page): return time.time() - seen.get(page, 0) < 2.5


def until(what, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if what(): return True
        time.sleep(.3)
    return False


def x(*a): return subprocess.run(["xdotool", *map(str, a)], capture_output=True, text=True).stdout.strip()


def key(*names):
    x("windowfocus", window)
    for n in names: x("key", n); time.sleep(.5)


def click(): x("mousemove", "--window", window, 400, 420, "click", 1); time.sleep(.6)     # in the page, beside everything


def title(): return x("getwindowname", window)


def picture(name):
    if os.environ.get("TABS_PICTURES"): subprocess.run("import -window root '%s/%s.png'" % (os.environ["TABS_PICTURES"], name), shell=True)


def processes(): return len(subprocess.run(["pgrep", "-P", str(browser.pid), "-f", "WebKitWebProcess"], capture_output=True, text=True).stdout.split())


def start(*pages, sleep=True, wait=None):
    global browser, window
    for d in (seen, place, loads, asked, sent, said): d.clear()
    posts.clear(); go_on.clear(); home = tempfile.mkdtemp(dir=T); os.makedirs(home + "/.config/g4-browser")
    if not sleep: open(home + "/.config/g4-browser/settings.ini", "w").write("[tabs]\nsleep=false\n")
    env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}
    env.update(HOME=home, WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", G_MESSAGES_DEBUG="all")
    browser = subprocess.Popen([T + "/g4-browser", *["%s/%s" % (site, p) for p in pages]], env=env, stdout=open(T + "/log", "a"), stderr=subprocess.STDOUT)
    if not until(lambda: all(alive(p) for p in (pages if wait is None else wait)), 60): ok(False, "the pages start: " + str(sorted(seen))); sys.exit(1)
    window = x("search", "--onlyvisible", "--name", "page").split("\n")[-1]


def end(): browser.terminate(); browser.wait(20)


def on(): key("ctrl+Tab"); time.sleep(.6)


def order():
    memory(300); start("slow-a", "slow-b", "slow-c", "slow-d"); at_once = min(os.cpu_count(), 2)
    ok(sent["slow-a"] <= asked["slow-c"], "the page in front comes before the third"); n = sorted(asked, key=asked.get)
    ok(n == ["slow-a", "slow-b", "slow-c", "slow-d"], "in their order: " + " ".join(n))
    most = max(sum(asked[b] <= asked[a] < sent[b] for b in asked) for a in asked); ok(most <= at_once, "%d at a time at most, on %d processors" % (most, os.cpu_count()))


def stuck():     # both places taken by pages that never finish
    memory(300); t = time.time(); start("one", "stuck", "stuck?2", "last", wait=["one", "last"]); ok(True, "two pages that never finish don't hold up the last: it was there after %d s" % (asked["last"] - t))


def busy():     # pages that load and compute, as they do on a Mac for a minute and more
    memory(300); quiet(.05); start("one", "stuck", "two", "last", wait=["one"]); time.sleep(8); ok(list(loads) == ["one"], "while the processor has nothing to spare, the others wait: " + " ".join(loads))
    ok(until(lambda: "stuck" in loads, 14), "but not for ever, when none loads (a page in front that moves all the time): page two begins"); time.sleep(22); ok("two" not in loads, "with one that loads and gets no further, the next waits: " + " ".join(loads))
    quiet(.95); t = time.time(); ok(until(lambda: alive("last"), 25) and "two" in loads, "the processor has time again: the others load, the last after %d s" % (asked["last"] - t)); end()
    quiet(.05); start("one", "stuck", "stuck?2", "two", "last", wait=["one"]); until(lambda: loads.get("stuck"), 25); t = asked["stuck"]; ok(until(lambda: loads.get("stuck") == 2, 75) and time.time() - t > 55, "never a moment to spare: the next begins %d s after one that still loads" % (time.time() - t))
    t = time.time(); ok(not until(lambda: "two" in loads, 75), "with two that load, the one after them waits longer"); ok(until(lambda: "two" in loads, 60), "but it begins too, after %d s" % (time.time() - t)); quiet(.95)


def link():     # a link opened in the background, by the middle button, while the page in front moves all the time
    memory(300); quiet(.05); start("link"); time.sleep(17); x("mousemove", "--window", window, 400, 420, "click", 2); t = time.time()
    ok(until(lambda: alive("behind"), 6) and title() == "page link", "a link opened behind a page that moves all the time loads at once: after %.1f s" % (time.time() - t)); quiet(.95)


def wait():
    memory(60); start("one", "two", "three", wait=["one"]); time.sleep(8); picture("waiting")
    ok("two" not in loads and "three" not in loads, "short of memory: the others wait"); ok(processes() == 1, "and have no process: %d" % processes())
    on(); ok(until(lambda: alive("two"), 20) and "three" not in loads, "clicked, page two loads"); memory(300); ok(until(lambda: alive("three"), 20), "with memory again, page three loads by itself")


def sleep():
    memory(300); start("one", "two", "form", "clean-form", "last"); ok(title() == "page one", "the first page is in front: " + title())
    click(); key("End"); ok(until(lambda: place["one"] > 1000, 5), "page one is scrolled down: %d" % place["one"]); where = place["one"]
    on(); click(); key("Next"); until(lambda: place["two"] > 0, 5); two = place["two"]
    on(); click(); key("Tab"); x("type", "--delay", "60", "typed"); time.sleep(1); on(); on(); time.sleep(6)
    ok(title() == "page last" and all(alive(p) for p in ("one", "two", "form", "clean-form")), "all five live while there's memory: " + title())
    memory(60); ok(until(lambda: not alive("one"), 25), "short of memory: page one, left for longest, sleeps")
    ok(until(lambda: not alive("two"), 12), "then page two"); ok(until(lambda: not alive("clean-form"), 20), "then the form nobody typed into"); picture("asleep")
    time.sleep(12); ok(alive("form"), "the form with something typed into it stays awake"); ok(alive("last"), "the page in front stays awake")
    memory(300); time.sleep(1); n = loads["one"]; on(); ok(until(lambda: alive("one"), 20), "clicked again, page one lives"); time.sleep(1.5)
    ok(title() == "page one", "with its title: " + title()); ok(abs(place["one"] - where) < 2, "at its place: %d, it was at %d" % (place["one"], where))
    ok(loads["one"] == n, "from the cache, without asking the site again: %d" % (loads["one"] - n))
    on(); ok(until(lambda: alive("two"), 20) and until(lambda: abs(place["two"] - two) < 2, 4), "page two too: %d, it was at %d" % (place["two"], two))


def talk():     # it changes its title, and has been left for longest
    memory(300); start("talker", "two", "last"); on(); on(); time.sleep(6); memory(60)
    ok(until(lambda: not alive("two"), 30) and alive("talker"), "page two sleeps before the one that changes its title"); ok(until(lambda: not alive("talker"), 15), "which sleeps when no other is left")


def form():
    memory(300); start("send", "send-on", "last"); click(); ok(until(lambda: alive("sent"), 10), "a form is sent"); on(); click(); time.sleep(1.5); ok("/sent-on" in posts and loads.get("sent-on"), "another, whose answer lies elsewhere")
    on(); time.sleep(6); memory(60); ok(until(lambda: not alive("sent-on"), 30), "the page a form led to sleeps"); time.sleep(14); ok(alive("sent"), "the answer to a sent form stays awake")
    memory(300); n = len(posts); on(); on(); ok(until(lambda: alive("sent-on"), 20) and len(posts) == n, "woken, without anything being sent again: %d" % (len(posts) - n))


def leave():
    memory(300); start("asks", "two", "last"); click(); on(); on(); time.sleep(6); memory(60)
    ok(until(lambda: not alive("two"), 30), "page two sleeps"); time.sleep(14); ok(alive("asks"), "the one that asks before it's left stays awake")


def words():
    memory(300); start("fails", "two", "last"); click(); time.sleep(3); t = title(); on(); on(); time.sleep(6); memory(60)
    ok(until(lambda: not alive("two"), 30), "page two sleeps"); time.sleep(14); ok(processes() == 2, "the words that a page didn't come stay: %d processes" % processes())
    on(); ok(title() == t != "page fails", "and are there again: " + title())


def together():
    memory(300); start("parent", "other"); click(); ok(until(lambda: alive("child"), 15), "a page opens another in a tab"); time.sleep(1)
    for _ in range(4):
        if title() == "page other": break
        on()
    time.sleep(5); memory(60); time.sleep(28); ok(title() == "page other" and alive("parent") and alive("child"), "the two that share a process stay awake")


def plays(what):
    memory(300); start(what, "two", "last"); click(); until(lambda: what in said, 10); ok(said.get(what) == "plays", "it plays: " + said.get(what, "nothing said")); on(); on(); time.sleep(6); memory(60)
    ok(until(lambda: not alive("two"), 30), "page two sleeps"); time.sleep(14); ok(alive(what), "the one with the %s stays awake" % what)


def sound(): plays("sound")


def video():
    subprocess.run("gst-launch-1.0 -q videotestsrc num-buffers=150 ! video/x-raw,width=64,height=48,framerate=15/1 ! vp8enc ! webmmux ! filesink location=%s/film.webm" % T, shell=True, check=True); plays("video")


def camera():     # (with the engine's pretended camera: this machine has none)
    memory(300); start("camera"); click(); until(lambda: "camera" in said, 10); ok(said.get("camera") == "refused NotAllowedError", "the Browser gives no page a camera or microphone: " + said.get("camera", "nothing said"))


def download():
    memory(300); start("getter", "two", "last"); click(); time.sleep(2); on(); on(); time.sleep(6); memory(60)
    ok(until(lambda: not alive("two"), 30), "page two sleeps"); time.sleep(12); ok(alive("getter"), "the tab with the download stays awake"); go_on.set(); ok(until(lambda: not alive("getter"), 40), "and sleeps when it's finished")


def close():     # with the button on the tab, while it sleeps: the window has two tabs less, and lives
    memory(300); start("one", "two", "last"); on(); on(); time.sleep(6); memory(60); ok(until(lambda: not alive("one") and not alive("two"), 40), "two sleep"); picture("two-asleep")
    memory(300); key("ctrl+w"); time.sleep(1); ok(browser.poll() is None and title() != "page last", "the page in front closed, one that slept is shown: " + title())
    ok(until(lambda: alive("two") or alive("one"), 20), "and wakes"); key("ctrl+w", "ctrl+w"); ok(until(lambda: browser.poll() is not None, 10), "the last closed, the Browser ends: %s" % browser.poll())


def off(): memory(60); start("one", "last", sleep=False, wait=["one"]); on(); until(lambda: alive("last"), 20); time.sleep(28); ok(alive("one") and alive("last"), "turned off in the menu: nobody sleeps")


def swaps(free=None, used=0, disk=None, packed=.4):     # KB in the compressed memory; and a swap file: (its name, KB, KB used)
    lines = ["Filename Type Size Used Priority"]
    if free is not None: lines.append("/dev/zram0 partition %d %d 100" % (free + used, used)); open(T + "/mm_stat", "w").write("%d %d %d 0 0 0 0\n" % (used * 1024, used * 1024 * packed, used * 1024 * packed))
    if disk: lines.append("%s file %d %d 10" % disk)
    with open(T + "/new", "w") as f: f.write("\n".join(lines) + "\n")
    os.rename(T + "/new", T + "/swaps")


def log(since=0): return open(T + "/log", errors="replace").read()[since:] if os.path.exists(T + "/log") else ""


def happened(what, page, since): return "%s: %s/%s\n" % (what, site, page) in log(since)


def three(first="one"):     # three tabs, the last in front, the first left for longest
    global mark
    mark = len(log()); memory(300); start(first, "two", "last"); on(); on(); time.sleep(6); ok(title() == "page last", "the last is in front: " + title())


def away():
    swaps(free=250000); three("form"); time.sleep(1); memory(60)
    ok(until(lambda: happened("is away", "form", mark), 25), "short of memory: the page left for longest is put away"); ok(alive("form") and processes() == 3, "and lives on"); memory(300); time.sleep(6)
    ok(not happened("is put away", "two", mark), "with memory again, no other is"); n = dict(loads); on(); time.sleep(1); ok(title() == "page form" and alive("form") and loads == n, "clicked, it's there, and nothing was loaded again")
    for _ in range(4):     # (a busy machine may miss the click or a key)
        click(); key("Tab"); x("type", "--delay", "60", "typed")
        if until(lambda: said.get("form", "").endswith("typed"), 6): break
    ok(said.get("form", "").endswith("typed"), "typed into it: " + said.get("form", "nothing")); on(); on(); time.sleep(6); m = len(log()); memory(60)
    ok(until(lambda: happened("is away", "two", m), 30), "page two is put away"); ok(until(lambda: not alive("two"), 40), "it wasn't enough: page two sleeps"); time.sleep(12)
    ok(until(lambda: alive("form"), 5), "the form with something typed into it lives on"); ok(not happened("is put away", "form", m), "and isn't put away"); memory(300)


def full():
    swaps(free=20000, used=200000); three(); memory(60); ok(until(lambda: not alive("one"), 25) and not happened("is put away", "one", mark), "no room in the compressed memory: page one sleeps, as before"); end()
    swaps(free=250000, used=100000, packed=.8); three(); memory(60); ok(until(lambda: not alive("one"), 25) and not happened("is put away", "one", mark), "it hardly gets smaller there: it sleeps too"); end()
    swaps(); three(); memory(60); ok(until(lambda: not alive("one"), 25) and not happened("is put away", "one", mark), "no swap at all: it sleeps too")


def disk():     # (TABS_LONG_AGO is 20 seconds here)
    for turns, used, away in ((0, 0, True), (1, 0, False), (0, 1200000, False)):
        open(T + "/rotational", "w").write("%d\n" % turns); swaps(free=1000, used=200000, disk=(T + "/swaps", 2000000, used)); three(); time.sleep(20); memory(60)
        until(lambda: happened("is away", "one", mark) or not alive("one"), 25); is_away = happened("is away", "one", mark); ok(is_away == away, "left for long, a disk that %s and is %s: %s" % ("turns" if turns else "doesn't turn", "more than half full" if used else "empty", "put away" if is_away else "asleep")); end()
    open(T + "/rotational", "w").write("0\n"); swaps(free=1000, used=200000, disk=(T + "/swaps", 2000000, 0)); three(); memory(60); ok(until(lambda: not alive("one"), 12) and not happened("is put away", "one", mark), "left a moment ago: not on the disk, it sleeps")


def restless():
    swaps(free=250000); three(); memory(60); ok(until(lambda: happened("is away", "one", mark), 25), "page one is put away"); memory(300)
    for f in os.listdir(T + "/status"): open(T + "/status/" + f, "w").write("RssAnon: 60000 kB\nVmSwap: 0 kB\n")
    time.sleep(2); m = len(log()); memory(60); ok(until(lambda: happened("is away", "two", m), 30), "it took its memory back: the next time it's page two"); ok(until(lambda: not alive("one"), 20) and not happened("is put away", "one", m), "and page one sleeps")


idle_share = .95
parts = [order, stuck, busy, link, wait, sleep, talk, form, leave, words, together, sound, video, camera, download, close, off, away, full, disk, restless]
try:
    flags = subprocess.run("pkg-config --cflags --libs webkit2gtk-4.1 libxml-2.0 gtk+-3.0", shell=True, capture_output=True, text=True).stdout.split()
    with open(T + "/test.c", "w") as f:     # the Browser, with the engine's pretended camera and microphone
        f.write("#define _GNU_SOURCE\n#include <webkit2/webkit2.h>\n#define webkit_settings_set_media_playback_requires_user_gesture(s, on) \\\n"
                "  (webkit_settings_set_enable_mock_capture_devices(s, TRUE), (webkit_settings_set_media_playback_requires_user_gesture)(s, on))\n#include \"%s/g4-browser.c\"\n"
                % src)
    os.mkdir(T + "/part"); os.mkdir(T + "/status"); part = subprocess.run("pkg-config --cflags --libs webkit2gtk-web-extension-4.1", shell=True, capture_output=True, text=True).stdout.split()
    with open(T + "/part.c", "w") as f:     # the page's part, that says to have 60 MB, and to have moved them when it has asked for it
        f.write("""#include "%s/page-part.c"
#include <unistd.h>
#include <sys/syscall.h>
static void has(int there, int out)
{
	g_autofree char *name = g_strdup_printf("%s/status/%%d", getpid()), *s = g_strdup_printf("RssAnon: %%d kB\\nVmSwap: %%d kB\\n", there, out);
	g_file_set_contents(name, s, -1, NULL);
}
__attribute__((constructor)) static void begins(void) { has(60000, 0); }
int test_madvise(void *p, size_t n, int what) { static int told; if (!told++) has(5000, 55000); return syscall(SYS_madvise, p, n, what); }
""" % (src, T))
    subprocess.run(["cc", "-O1", "-w", "-shared", "-fPIC", "-Dmadvise=test_madvise", "-o", T + "/part/g4-page.so", T + "/part.c", *part], check=True)
    subprocess.run(["cc", "-O1", "-g", "-std=gnu11", "-Wall", "-Wextra", "-Wno-unused-parameter", '-DTABS_MEMINFO="%s/meminfo"' % T, "-DTABS_LEFT_AGO=4", "-DTABS_LONG_AGO=20", '-DPAGE_PART="%s/part"' % T, '-DTABS_SWAPS="%s/swaps"' % T, '-DTABS_ZRAM="%s/mm_stat%%.0s"' % T, '-DTABS_STATUS="%s/status/%%d"' % T, '-DTABS_TURNS="%s/rotational%%.0s"' % T,
                    '-DTABS_STAT="%s/stat"' % T, "-o", T + "/g4-browser",
                    T + "/test.c", src + "/reader.c", "-I" + src, *flags, "-lm"], check=True)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H); server.daemon_threads = True; threading.Thread(target=server.serve_forever, daemon=True).start(); threading.Thread(target=stat, daemon=True).start(); site = "http://127.0.0.1:%d" % server.server_port
    for part in [p for p in parts if not sys.argv[1:] or p.__name__ in sys.argv[1:]]:
        print("-- " + part.__name__, flush=True); part()
        if browser.poll() is None: end()
finally:
    if "browser" in globals() and browser.poll() is None: browser.kill()
    if bad: print(open(T + "/log").read()[-1500:])
    go_on.set(); shutil.rmtree(T, ignore_errors=True)
print("%d faults" % bad); sys.exit(bad > 0)
