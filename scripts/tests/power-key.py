#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The power key asks first (shell/powerkey.h): the desktop takes it from elogind, and the key that wakes a dark screen
does nothing else. g4-shell on a screen of its own, with a stand-in for elogind on a system bus of the test's own, and
made-up commands in place of the ones that would shut something down. Natively in the VM, about a minute.
    scripts/tests/power-key.py [PICTURE.png]
    scripts/tests/power-key.py elogind LOG [refuse]      (the stand-in)"""
import os, pathlib, re, shutil, signal, subprocess, sys, tempfile, time

if sys.argv[1:2] == ["elogind"]:
    from gi.repository import Gio, GLib
    log, refuse, kept = sys.argv[2], len(sys.argv) > 3, []
    XML = """<node><interface name='org.freedesktop.login1.Manager'><method name='Inhibit'><arg type='s' direction='in'/><arg type='s' direction='in'/>
<arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='h' direction='out'/></method></interface></node>"""
    def say(t):
        with open(log, "a") as f: f.write(t + "\n")
    def call(bus, sender, path, iface, method, args, inv):
        say("asked " + " | ".join(args.unpack()))
        if refuse: inv.return_dbus_error("org.freedesktop.DBus.Error.AccessDenied", "no"); return
        r, w = os.pipe(); kept.append(r); files = Gio.UnixFDList.new(); i = files.append(w); os.close(w)
        GLib.io_add_watch(r, GLib.IO_HUP, lambda *a: say("let go") or False)
        inv.return_value_with_unix_fd_list(GLib.Variant("(h)", (i,)), files)
    Gio.bus_own_name(Gio.BusType.SYSTEM, "org.freedesktop.login1", 0,
                     lambda bus, n: bus.register_object("/org/freedesktop/login1", Gio.DBusNodeInfo.new_for_xml(XML).interfaces[0], call, None, None), None, lambda *a: sys.exit("no name"))
    GLib.MainLoop().run()

S = pathlib.Path(__file__).resolve().parents[2]; HOME = pathlib.Path(os.environ["HOME"]); bad = 0; procs = []
(HOME / "work").mkdir(exist_ok=True); T = pathlib.Path(tempfile.mkdtemp(prefix="power-key.", dir=HOME / "work")); BR = HOME / "work/buildroot-ppc/usr/share"
def ok(what, good, more=""):
    global bad; bad += not good; print("%s  %s%s" % ("PASS" if good else "FAIL", what, "" if good else "   [%s]" % (more,)), flush=True)
def start(*a, **k): p = subprocess.Popen([str(x) for x in a], start_new_session=True, stdin=subprocess.DEVNULL, **k); procs.append(p); return p
def out(*a): return subprocess.run([str(x) for x in a], capture_output=True, text=True).stdout
def text(f): return (T / f).read_text() if (T / f).exists() else ""
def until(f, s=10):
    end = time.time() + s
    while time.time() < end and not f(): time.sleep(.1)
    return bool(f())

def main():
    shutil.copytree(S / "shell", T / "b"); (T / "data").mkdir(); subprocess.run("cp -as %s/g4linux/. %s/data/" % (BR, T), shell=True, stderr=subprocess.DEVNULL)
    c = T / "b/g4-shell.c"; c.write_text(c.read_text().replace('#define DATA "/usr/share/g4linux"', '#define DATA "%s/data"' % T))
    h = T / "b/powerkey.h"; x = h.read_text()      # (a quicker thread, and a signal that holds the desktop up for five seconds)
    for a, b in (("POWER_BEAT_S 30 ", "POWER_BEAT_S 1 "), ("POWER_STILL_MS 10000", "POWER_STILL_MS 1500"), ("static void powerkey_start(void)\n{\n", "static gboolean held(gpointer u) { (void)u; g_usleep(5000000); return TRUE; }\nstatic void powerkey_start(void)\n{\n\tg_unix_signal_add(SIGUSR2, held, NULL);\n")):
        assert x.count(a) == 1, a; x = x.replace(a, b)
    h.write_text(x)
    m = subprocess.run(["make", "-C", T / "b", "g4-shell", "CFLAGS=-O1 -g"], capture_output=True, text=True)
    ok("g4-shell builds, without a warning", m.returncode == 0 and "warning" not in m.stderr, m.stderr[-600:])
    if m.returncode: return
    for d in ("bin", "run", "home/.config/g4linux"): (T / d).mkdir(parents=True)
    (T / "run").chmod(0o700); (T / "home/.config/g4linux/welcomed").touch()
    (T / "bin/loginctl").write_text("#!/bin/sh\necho \"$*\" >> %s/did\n" % T); (T / "bin/loginctl").chmod(0o755)
    (T / "bus.conf").write_text("<busconfig><type>session</type><listen>unix:path=%s/sys</listen><policy context='default'><allow send_destination='*' eavesdrop='true'/><allow eavesdrop='true'/><allow own='*'/></policy></busconfig>" % T)
    r, w = os.pipe(); xvfb = start("Xvfb", "-displayfd", w, "-screen", "0", "1024x768x24", "-nolisten", "tcp", pass_fds=(w,), stderr=subprocess.DEVNULL); os.close(w)
    os.environ.update(DISPLAY=":" + os.read(r, 20).decode().strip(), HOME=str(T / "home"), XDG_RUNTIME_DIR=str(T / "run"), XDG_CONFIG_HOME=str(T / "home/.config"), XDG_CACHE_HOME=str(T / "home/.cache"),
                      NO_AT_BRIDGE="1", GTK_A11Y="none", GTK_THEME="G4", XDG_DATA_DIRS="%s:/usr/local/share:/usr/share" % BR, DBUS_SYSTEM_BUS_ADDRESS="unix:path=%s/sys" % T, G4_SHELL_TEST="1", PATH="%s/bin:%s" % (T, os.environ["PATH"]))
    start("dbus-daemon", "--config-file=%s/bus.conf" % T, "--nofork", "--nopidfile", stderr=subprocess.DEVNULL); until(lambda: (T / "sys").exists())
    wm = subprocess.run(["make", "-s", "-j4", "-C", shutil.copytree(S / "apps/wm", T / "wm"), "CFLAGS=-O1"], capture_output=True, text=True)
    start(T / "wm/g4-wm", stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); ok("g4-wm builds and runs", until(lambda: "window id" in out("xprop", "-root", "_NET_SUPPORTING_WM_CHECK")), wm.stderr[-300:])
    did = lambda: text("did").split("\n")[:-1]
    def asks():         # the question's window: of a question's size, and to be seen
        n = 0
        for w, x, y in re.findall(r'(0x[0-9a-f]+) (?:\(has no name\)|"[^"]*"): \("g4-shell" "G4 Linux"\) +(\d+)x(\d+)\+', out("xwininfo", "-root", "-tree")):
            n += 250 < int(x) < 700 and 90 < int(y) < 400 and "IsViewable" in out("xwininfo", "-id", w)
        return n
    def shell(how):
        (T / "elog").unlink(missing_ok=True); e = start(sys.executable, __file__, "elogind", T / "elog", *how); until(lambda: "login1" in out("dbus-send", "--system", "--print-reply", "--dest=org.freedesktop.DBus", "/", "org.freedesktop.DBus.ListNames"))
        p = start("dbus-run-session", "--", T / "b/g4-shell", stdout=open(T / "log", "a"), stderr=subprocess.STDOUT); until(lambda: text("elog"), 20); time.sleep(3); return e, p
    key = lambda k, s=1.2: (subprocess.run(["xdotool", "key", k]), time.sleep(s))
    e, p = shell([])
    ok("it asks elogind for the power key, once, and keeps it", text("elog") == "asked handle-power-key | G4 Linux | The power key asks first | block\n", text("elog"))
    key("XF86PowerOff"); n = asks(); ok("the key asks, and nothing has happened yet", n == 1 and not did(), (n, did()))
    if len(sys.argv) > 1: subprocess.run(["import", "-window", "root", sys.argv[1]])
    key("XF86PowerOff"); n = asks(); ok("...a second press brings no second question", n == 1 and not did(), (n, did()))
    key("Escape"); n = asks(); ok("...Escape: it's gone, and the Mac goes on", n == 0 and not did(), (n, did()))
    key("XF86PowerOff"); key("Return"); ok("...Return shuts down, once", did() == ["poweroff"] and asks() == 0, did()); (T / "did").unlink(missing_ok=True)
    key("XF86PowerOff"); key("Tab", .2); key("Return"); ok("...one button on is Restart", did() == ["reboot"], did()); (T / "did").unlink(missing_ok=True)
    def dark(how, again):
        for a in how: subprocess.run(a)
        time.sleep(.4); again(); time.sleep(1); n = asks(); return n == 0 and not did(), (n, did())
    def wake(): subprocess.run(["xset", "s", "reset"]); subprocess.run(["xdotool", "key", "XF86PowerOff"])      # (Xvfb has no screen to switch on by itself: in this order, as the X server of a Mac does)
    ok("a dark screen: the key wakes the Mac, and doesn't ask", *dark([["xset", "s", "activate"]], wake))
    time.sleep(.5); key("XF86PowerOff"); n = asks(); ok("...the next press does", n == 1 and not did(), (n, did())); key("Escape")
    dim = ["xprop", "-root", "-f", "_G4_LOCK_DIMMED", "32c", "-set", "_G4_LOCK_DIMMED", "1"]; bright = ["xprop", "-root", "-remove", "_G4_LOCK_DIMMED"]
    ok("a dimmed screen that g4-lock brightens after the key: no question", *dark([dim], lambda: (subprocess.run(["xdotool", "key", "XF86PowerOff"]), time.sleep(.05), subprocess.run(bright))))
    ok("...or just before the key", *dark([dim], lambda: (subprocess.run(bright), subprocess.run(["xdotool", "key", "XF86PowerOff"]))))
    ok("...or not at all", *dark([dim], lambda: subprocess.run(["xdotool", "key", "XF86PowerOff"]))); subprocess.run(bright); time.sleep(1)
    subprocess.run(["setxkbmap", "de"]); time.sleep(1); key("XF86PowerOff"); n = asks(); ok("after a change of the keyboard's layout it asks as before", n == 1, n); key("Escape")
    full = start("xterm", "-fullscreen", "-e", "sleep 60") if shutil.which("xterm") else None
    if full: time.sleep(2); key("XF86PowerOff"); n = asks(); front = out("xdotool", "getactivewindow").strip(); ok("over a program that fills the screen it asks too, in front", n == 1, n); key("Escape"); ok("...and takes the keys (Escape closed it)", asks() == 0); full.kill()
    one, two = text("elog"), "let go\nasked handle-power-key | G4 Linux | The power key asks first | block\n"; time.sleep(4)
    ok("nothing frozen: the lock stays where it is", one.count("asked") == 1 and text("elog") == one, text("elog"))
    xvfb.send_signal(signal.SIGSTOP); ok("the X server frozen: elogind has the key again", until(lambda: text("elog") == one + "let go\n", 8), text("elog"))
    time.sleep(3); xvfb.send_signal(signal.SIGCONT); ok("...and the desktop once X is back", until(lambda: text("elog") == one + two, 8), text("elog")); time.sleep(.5)
    key("XF86PowerOff"); n = asks(); ok("...and asks as before", n == 1 and not did(), (n, did())); key("Escape")
    os.kill(int(out("pgrep", "-g", p.pid, "-x", "g4-shell").split()[0]), signal.SIGUSR2); ok("the desktop itself stuck: elogind has the key", until(lambda: text("elog") == one + two + "let go\n", 5), text("elog"))
    ok("...and the desktop once it goes on", until(lambda: text("elog") == one + two + two, 10), text("elog")); time.sleep(.5)
    key("XF86PowerOff"); n = asks(); ok("...and asks as before", n == 1 and not did(), (n, did())); key("Escape")
    os.killpg(p.pid, signal.SIGTERM); ok("the desktop gone: elogind has the key again", until(lambda: text("elog").endswith("let go\n")), text("elog"))
    os.killpg(e.pid, signal.SIGKILL); e.wait(); (T / "did").unlink(missing_ok=True); time.sleep(1); e, p = shell(["refuse"]); key("XF86PowerOff"); n = asks()
    ok("elogind says no: the key stays its own, and the desktop doesn't ask as well", n == 0 and not did() and "keeps the power key" in text("log"), (n, did()))
    ok("g4-shell complains of nothing", "CRITICAL" not in text("log") and "BadAccess" not in text("log"), text("log")[-400:])

try: main()
finally:
    for p in reversed(procs):
        try: os.killpg(p.pid, signal.SIGTERM)
        except ProcessLookupError: pass
    time.sleep(.5)
    for p in procs:
        try: os.killpg(p.pid, signal.SIGKILL)
        except ProcessLookupError: pass
    shutil.rmtree(T, ignore_errors=True)
print("all passed" if not bad else "%d failed" % bad); sys.exit(bool(bad))
