#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""In Dark, websites that have a dark version are asked for it, and the Browser's own start page is dark; in Light, both
are light; a page that's open follows a switch at once. With the real g4-settingsd, its GTK module and G4 Linux's theme,
on a virtual screen. Run in the build VM (a minute):   browser-dark.py [FOLDER with the Browser's source; this tree's]
Needs xvfb-run, xdotool, ImageMagick, a compiler and WebKitGTK's files.
"""
import http.server, os, shutil, subprocess, sys, tempfile, threading, time
sys.dont_write_bytecode = True
if not os.environ.get("DARK_SCREEN"):
    os.environ["DARK_SCREEN"] = "1"
    os.execvp("xvfb-run", ["xvfb-run", "-a", "-s", "-screen 0 1024x768x24", "dbus-run-session", sys.executable, __file__, *sys.argv[1:]])
top = os.path.dirname(os.path.abspath(__file__)) + "/../.."; src = sys.argv[1] if len(sys.argv) > 1 else top + "/browser"
T = tempfile.mkdtemp(prefix="browser-dark-", dir=os.environ.get("TMPDIR", "/var/tmp")); bad = 0; said = []
PAGE = b"""<!DOCTYPE html><meta charset=utf-8><title>page</title><script>var d = matchMedia("(prefers-color-scheme: dark)");
function tell() { fetch("/tell?" + (d.matches ? "dark" : "light")) } d.addEventListener("change", tell); tell()</script>"""


class H(http.server.BaseHTTPRequestHandler):
    def do_GET(s):
        if s.path.startswith("/tell?"): said.append(s.path[6:])
        body = PAGE if s.path == "/page" else b""
        s.send_response(200); s.send_header("Content-Type", "text/html"); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)

    def log_message(s, *a): pass


def ok(good, what):
    global bad
    print(("ok: " if good else "BAD: ") + what, flush=True); bad += not good


def until(what, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if what(): return True
        time.sleep(.2)
    return False


def choose(mode):
    with open(home + "/.config/g4linux/new", "w") as f: f.write("mode=%s\naccent=blue\n" % mode)
    os.rename(home + "/.config/g4linux/new", home + "/.config/g4linux/appearance")


def middle():     # the start page's colour below its words
    return subprocess.run("import -window root -crop 1x1+500+640 +repage -depth 8 rgb:- | od -An -tx1 | tr -d ' \\n'", shell=True, capture_output=True, text=True).stdout


def start(theme, *what):
    global browser, daemon
    said.clear()
    with open(home + "/.config/gtk-3.0/settings.ini", "w") as f: f.write("[Settings]\ngtk-theme-name=%s\n" % theme)
    daemon = subprocess.Popen([T + "/settings/g4-settingsd"], env=env, stdout=log, stderr=log); time.sleep(1.5)
    browser = subprocess.Popen([T + "/browser/g4-browser", *what], env=env, stdout=log, stderr=log)


def stop():
    for p in (browser, daemon): p.terminate(); p.wait(20)


try:
    log = open(T + "/log", "a"); home = T + "/home"
    for d in ("/.config/g4linux", "/.config/gtk-3.0", "/.config/g4-browser"): os.makedirs(home + d)
    shutil.copytree(src, T + "/browser"); shutil.copytree(top + "/apps/settings", T + "/settings"); shutil.copytree(top + "/branding/desktop/theme", T + "/share/themes/G4")
    shutil.copy(src + "/start.html", home + "/.config/g4-browser/start.html")
    for d, what in (("browser", ["g4-browser"]), ("settings", ["g4-settingsd", "libg4-appearance.so"])):
        if subprocess.run(["make", "-j2", "CFLAGS=-O1", *what], cwd=T + "/" + d, stdout=log, stderr=log).returncode: print(open(T + "/log").read()[-3000:]); sys.exit(d + " can't be built")
    os.makedirs(T + "/gtk/modules"); shutil.copy(T + "/settings/libg4-appearance.so", T + "/gtk/modules/")
    env = {k: v for k, v in os.environ.items() if not k.startswith(("XDG_", "GTK_"))}
    env.update(HOME=home, GTK_PATH=T + "/gtk", XDG_DATA_DIRS=T + "/share:/usr/local/share:/usr/share", WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS="1", NO_AT_BRIDGE="1")
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H); threading.Thread(target=server.serve_forever, daemon=True).start()
    page = "http://127.0.0.1:%d/page" % server.server_port

    choose("light"); start("G4", page)
    ok(until(lambda: said, 40) and said == ["light"], "Light: the page is asked for its light version " + str(said))
    choose("dark"); ok(until(lambda: said[1:], 15) and said[1:] == ["dark"], "a switch to Dark: the open page turns dark " + str(said[1:]))
    choose("light"); ok(until(lambda: said[2:], 15) and said[2:] == ["light"], "and back to Light " + str(said[2:]))
    stop()
    choose("dark"); start("G4", page)
    ok(until(lambda: said, 40) and said == ["dark"], "started in Dark: the dark version, from the start " + str(said)); stop()
    start("Adwaita", page)
    ok(until(lambda: said, 40) and said == ["light"], "someone's own other theme stays as it is " + str(said)); stop()
    start("G4"); ok(until(lambda: middle() == "1e1e20", 40), "the start page in Dark is dark (#%s)" % middle())
    choose("light"); ok(until(lambda: middle() == "f5f5f7", 15), "and light in Light (#%s)" % middle()); stop()
finally:
    for p in ("browser", "daemon"):
        if p in globals() and globals()[p].poll() is None: globals()[p].kill()
    if not bad: shutil.rmtree(T, ignore_errors=True)
print("browser-dark: %s" % ("all as it should be" if not bad else "%d wrong; the log is %s/log" % (bad, T))); sys.exit(bad > 0)
