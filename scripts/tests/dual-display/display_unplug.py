# SPDX-License-Identifier: GPL-2.0-or-later
"""A display unplugged while windows are on it, and plugged in again (forge VM, Xorg's dummy driver):
g4-settingsd turns the gone display off, and g4-wm brings its windows onto the one that's left, every
Workspace's and minimised ones too; back again, they return.
   python3 display_unplug.py SETTINGSD WM UNPLUG_SO [SHELL]
With SHELL (g4-shell), the menu bar and the Dock move to the display that's left, and back."""
import os, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from own_procs import start, stop_all
from Xlib import display, X, Xatom, Xutil

DAEMON, WM, SO = sys.argv[1:4]
SHELL = sys.argv[4] if len(sys.argv) > 4 and not sys.argv[4].startswith('-') else None
BR = [d for d in ('/home/builder.guest/work/buildroot-ppc', '/home/builder.linux/work/buildroot-ppc', '/') if os.path.isdir(d)][0]
T = os.environ.get('G4_UNPLUG_DIR', '/tmp/g4-unplug')
os.makedirs(T + '/home', exist_ok=True); os.makedirs(T + '/run', exist_ok=True); os.chmod(T + '/run', 0o700)
N = ':188'
GONE = T + '/unplugged'
env = dict(os.environ, DISPLAY=N, HOME=T + '/home', XDG_CONFIG_HOME=T + '/home/.config', XDG_RUNTIME_DIR=T + '/run',
           NO_AT_BRIDGE='1', LANG='C.UTF-8', G4_WM_DEBUG='1')
fails = 0
n_mode = 0


def check(ok, what):
    global fails
    print(('ok   ' if ok else 'FAIL ') + what, flush=True)
    fails += not ok


def within(cond, s=40):
    end = time.monotonic() + s
    while time.monotonic() < end:
        if cond():
            return True
        time.sleep(.1)
    return bool(cond())


def xr(*a):
    return subprocess.run(['xrandr'] + list(a), env=env, capture_output=True, text=True).stdout


def plug(gone):
    """The cable out (its name) or in (''), and X saying that something changed."""
    global n_mode
    with open(GONE, 'w') as f:
        f.write(gone + '\n')
    n_mode += 1
    xr('--newmode', 'tell%d' % n_mode, '65', '1000', '1048', '1184', '1344', '700', '771', '777', '806')
    xr('--addmode', 'DUMMY0', 'tell%d' % n_mode)


def on(name):
    line = [l for l in xr('--current').splitlines() if l.startswith(name)][0]
    return any('x' in w and '+' in w for w in line.split())


def scene(left, primary):
    """The display that stays is DUMMY0 (1024x768); DUMMY1 (1280x1024) goes. LEFT: DUMMY1 is on its left."""
    what = 'DUMMY1 on the %s%s' % ('left' if left else 'right', ', the main one' if primary == 'DUMMY1' else '')
    plug('')
    ax = 1280 if left else 0
    bx = 0 if left else 1024
    xr('--output', 'DUMMY0', '--off', '--output', 'DUMMY1', '--off')
    xr('--fb', '2304x1024', '--output', 'DUMMY0', '--mode', '1024x768_d', '--pos', '%dx0' % ax,
       '--output', 'DUMMY1', '--mode', '1280x1024_d', '--pos', '%dx0' % bx, '--output', primary, '--primary')
    # (The arrangement kept, as Displays keeps it.)
    os.makedirs(T + '/home/.config/g4linux', exist_ok=True)
    with open(T + '/home/.config/g4linux/displays', 'w') as f:
        f.write('[Screens DUMMY0 DUMMY1]\nprimary=%s\nDUMMY0=1024x768+%d+0\nDUMMY1=1280x1024+%d+0\n' % (primary, ax, bx))
    d = display.Display(N)
    root = d.screen().root
    procs = [start([DAEMON], env=dict(env, LD_PRELOAD=SO, G4_TEST_UNPLUGGED=GONE), stdout=open(T + '/daemon.log', 'a'), stderr=subprocess.STDOUT)]
    time.sleep(3)
    procs.append(start([WM], env=env, stdout=open(T + '/wm.log', 'a'), stderr=subprocess.STDOUT))
    A = d.intern_atom
    within(lambda: root.get_full_property(A('_NET_SUPPORTING_WM_CHECK'), X.AnyPropertyType))
    time.sleep(1)
    if SHELL:
        procs.append(start(['dbus-run-session', '--', SHELL], env=dict(env, G4_ROOT=BR, XDG_DATA_DIRS=BR + '/usr/share:/usr/share'),
                           stdout=open(T + '/shell.log', 'a'), stderr=subprocess.STDOUT))

    def make(name, x, y, w=400, h=300):
        win = root.create_window(x, y, w, h, 0, d.screen().root_depth, background_pixel=0xcccccc)
        win.set_wm_name(name)
        win.set_wm_normal_hints(flags=Xutil.USPosition, x=x, y=y)
        win.map()
        d.sync()
        return win

    def geom(w):
        g = w.get_geometry()
        p = w.translate_coords(root, 0, 0)
        return (-p.x, -p.y, g.width, g.height)

    def message(w, name, *data):
        from Xlib.protocol import event
        e = event.ClientMessage(window=w, client_type=A(name), data=(32, (list(data) + [0] * 5)[:5]))
        root.send_event(e, event_mask=X.SubstructureRedirectMask | X.SubstructureNotifyMask)
        d.sync()

    def inside(w, W=1024, H=768):
        x, y, ww, h = geom(w)
        return x >= 0 and y >= 0 and x + ww <= W and y + h <= H

    def bars_on(x0, W, H):
        """The menu bar across the top of the display at X0, and the Dock on it?"""
        found = []
        for c in getattr(root.get_full_property(A('_NET_CLIENT_LIST'), Xatom.WINDOW), 'value', []):
            w = d.create_resource_object('window', c)
            try:
                t = w.get_full_property(A('_NET_WM_WINDOW_TYPE'), Xatom.ATOM)
                if t and A('_NET_WM_WINDOW_TYPE_DOCK') in t.value:
                    found.append(geom(w))
            except Exception:
                return False
        found.sort(key=lambda g: g[3])
        return len(found) == 2 and found[0][:3] == (x0, 0, W) and found[1][0] >= x0 and \
            found[1][0] + found[1][2] <= x0 + W and found[1][1] + found[1][3] == H

    managed = lambda ws: set(w.id for w in ws) <= set(getattr(root.get_full_property(A('_NET_CLIENT_LIST'), Xatom.WINDOW), 'value', []))
    mx, mw, mh = (bx, 1280, 1024) if primary == 'DUMMY1' else (ax, 1024, 768)
    if SHELL:
        check(within(lambda: bars_on(mx, mw, mh), 90), what + ': the menu bar and Dock on the main display')
    # (g4-wm opens a window on the display with the pointer.)
    subprocess.run(['xdotool', 'mousemove', str(ax + 500), '400'], env=env)
    here = make('Stays', ax + 100, 100)
    within(lambda: managed([here]))
    subprocess.run(['xdotool', 'mousemove', str(bx + 600), '500'], env=env)
    far = make('Far', bx + 800, 650)
    big = make('Big', bx + 60, 80, 1150, 850)
    zoomed = make('Zoomed', bx + 200, 200)
    away = make('Away', bx + 700, 500)
    mini = make('Mini', bx + 750, 600)
    every = [here, far, big, zoomed, away, mini]
    try:
        check(within(lambda: managed(every)), what + ': the windows open')
        message(zoomed, '_NET_WM_STATE', 1, A('_NET_WM_STATE_MAXIMIZED_VERT'), A('_NET_WM_STATE_MAXIMIZED_HORZ'))
        message(away, '_NET_WM_DESKTOP', 1, 2)
        message(mini, 'WM_CHANGE_STATE', 3)
        time.sleep(1.5)
        before = {w.id: geom(w) for w in (far, big)}
        gone = lambda w: bx <= geom(w)[0] < bx + 1280
        check(all(gone(w) for w in (far, big, zoomed)), '%s: windows on the display that will go: %r' %
              (what, [geom(w) for w in (far, big, zoomed)]))
        stays = geom(here)
        whole = geom(zoomed)
        plug('DUMMY1')
        check(within(lambda: not on('DUMMY1')), what + ': unplugged, it is turned off')
        size = lambda: root.get_geometry()
        check(within(lambda: (size().width, size().height) == (1024, 768)), what + ': the desktop is the size of the one left: %dx%d' %
              (size().width, size().height))
        check(within(lambda: ' primary ' in [l for l in xr('--current').splitlines() if l.startswith('DUMMY0')][0]),
              what + ': the one left is the main one')
        if SHELL:
            check(within(lambda: bars_on(0, 1024, 768)), what + ': the menu bar and Dock on the one left')
        for w, n in ((here, 'one that was there already'), (far, 'one from the display that went'), (zoomed, 'a zoomed one'),
                     (away, "another Workspace's"), (big, 'one larger than the display left')):
            check(within(lambda: inside(w), 15), '%s: %s is on it: %r' % (what, n, geom(w)))
        check(within(lambda: geom(here)[0] == stays[0] - ax), '%s: the one that was there already where it was on it: %r, was %r' %
              (what, geom(here), stays))
        if SHELL:
            check(geom(big)[3] > 600 and within(lambda: geom(zoomed)[3] > 600, 5),
                  '%s: the large ones use the height there is: %r' % (what, [geom(big), geom(zoomed)]))
        message(mini, '_NET_ACTIVE_WINDOW', 2, 0)
        check(within(lambda: inside(mini), 15), '%s: a minimised one comes back on it: %r' % (what, geom(mini)))
        plug('')
        check(within(lambda: on('DUMMY1')), what + ': plugged in again, it comes on')
        time.sleep(2)
        if SHELL:
            check(within(lambda: bars_on(mx, mw, mh)), what + ': the menu bar and Dock on the main display again')
        W, H = size().width, size().height
        check(all(inside(w, W, H) for w in every), what + ': every window on the desktop: %r' % ([geom(w) for w in every],))
        check(within(lambda: geom(here) == stays and geom(far) == before[far.id] and geom(big) == before[big.id]),
              what + ': and each back where it was: %r' % ([geom(here), geom(far), geom(big)],))
        check(within(lambda: gone(zoomed) and geom(zoomed) == whole), what + ': the zoomed one fills that display again: %r, was %r' %
              (geom(zoomed), whole))
        if '--seen' in sys.argv:
            print('     far, before %r, now %r; stays %r, now %r' % (before[far.id], geom(far), stays, geom(here)))
    finally:
        for w in every:
            w.destroy()
        d.sync()
        stop_all(procs)
        d.close()
        time.sleep(1)


conf = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'dummy.conf')
x = [start(['Xorg', N, '-config', conf, '-noreset', '-nolisten', 'tcp', '-novtswitch', '-sharevts', '-logfile', T + '/xorg.log'],
           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)]
try:
    check(within(lambda: subprocess.run(['xdpyinfo'], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0), 'X is up')
    xr('--newmode', '1024x768_d', '65', '1024', '1048', '1184', '1344', '768', '771', '777', '806')
    xr('--newmode', '1280x1024_d', '108', '1280', '1328', '1440', '1688', '1024', '1025', '1028', '1066')
    xr('--addmode', 'DUMMY0', '1024x768_d'); xr('--addmode', 'DUMMY1', '1280x1024_d')
    scene(False, 'DUMMY0')
    scene(True, 'DUMMY1')
finally:
    stop_all(x)
print('%d failed' % fails)
sys.exit(1 if fails else 0)
