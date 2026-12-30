# SPDX-License-Identifier: GPL-2.0-or-later
"""g4-shell and g4-wm on two displays (forge VM): an Xvfb screen of 2304x1024 split by RandR 1.5
monitors into a 1024x768 display and a 1280x1024 one, as a desktop G4 with an ADC panel and a
second monitor has them; RandR's primary output marks the main display. The menu bar and Dock
must sit on the main display, reserve their room there only, the wallpaper must cover each
display, and g4-wm's zoom must fill the main display between them. Cases: one display (as
before), the main display on the left, the main display on the right; and the Dock at the main
display's left or right edge, the screen's or the one where the other display begins; and one that's
to hide, which it does at the screen's edge and not where the other display begins, nor once that one is there.
   python3 shell_dualhead.py SHELL WM            """
import glob, os, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from own_procs import start, stop_all
from Xlib import display, X, Xatom

SHELL, WM = sys.argv[1], sys.argv[2]
T = '/tmp/g4-dual-display'
BR = sorted(glob.glob('/home/*/work/buildroot-ppc'))[0]
os.makedirs(T + '/home', exist_ok=True); os.makedirs(T + '/run', exist_ok=True); os.chmod(T + '/run', 0o700)
fails = 0


def check(ok, what):
    global fails
    print(('ok   ' if ok else 'FAIL ') + what)
    fails += not ok


def run_case(name, size, monitors, side='bottom', hide=None):
    """monitors: [(name, w, h, x, y, primary)]; side: the Dock's edge; hide: it's to hide there, and whether it then may"""
    names = ['one', 'short-main', 'main-right', 'tall-main', 'side-outer', 'side-inner', 'side-right', 'hide-outer', 'hide-inner']
    place = T + '/home/.config/g4linux/dock-place'
    os.makedirs(os.path.dirname(place), exist_ok=True)
    if side != 'bottom':
        open(place, 'w').write('[Dock]\nSide=%s\n%s' % (side, 'Hide=yes\n' if hide is not None else ''))
    elif os.path.exists(place):
        os.remove(place)
    dpy_n = ':%d' % (182 + names.index(name))
    env = dict(os.environ, DISPLAY=dpy_n, HOME=T + '/home', XDG_CONFIG_HOME=T + '/home/.config', XDG_RUNTIME_DIR=T + '/run',
               XDG_DATA_DIRS=BR + '/usr/share:/usr/share', G4_ROOT=BR, NO_AT_BRIDGE='1', GTK_OVERLAY_SCROLLING='0', LANG='C.UTF-8')
    procs = []
    # Xorg's dummy driver: real RandR outputs and CRTCs (DUMMY0, DUMMY1), as KMS gives a
    # Mac with two displays. (Xvfb takes no RandR monitors; GTK has no Xinerama.)
    conf = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'dummy.conf')
    procs.append(start(['Xorg', dpy_n, '-config', conf, '-noreset', '-nolisten', 'tcp', '-novtswitch', '-sharevts',
                                   '-logfile', T + '/xorg-%s.log' % name], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
    time.sleep(3)
    try:
        x = lambda *a: subprocess.run(['xrandr'] + list(a), env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        x('--newmode', '1024x768_d', '65', '1024', '1048', '1184', '1344', '768', '771', '777', '806')
        x('--newmode', '1280x1024_d', '108', '1280', '1328', '1440', '1688', '1024', '1025', '1028', '1066')
        cmd = ['--fb', size]
        for i, (mn, w, h, mx, my, prim) in enumerate(monitors):
            o = 'DUMMY%d' % i
            x('--addmode', o, '%dx%d_d' % (w, h))
            cmd += ['--output', o, '--mode', '%dx%d_d' % (w, h), '--pos', '%dx%d' % (mx, my)] + (['--primary'] if prim else [])
        if len(monitors) == 1:
            cmd += ['--output', 'DUMMY1', '--off']
        x(*cmd)
        print('== %s: %s' % (name, subprocess.run(['xrandr', '--listmonitors'], env=env, capture_output=True, text=True).stdout.replace('\n', ' | ')))
        sh = start(['dbus-run-session', '--', SHELL], env=env, stdout=open(T + '/shell-%s.log' % name, 'w'), stderr=subprocess.STDOUT)
        procs.append(sh)
        time.sleep(6)
        wm = start([WM], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(wm)
        time.sleep(4)
        d = display.Display(dpy_n)
        root = d.screen().root
        A = lambda n: d.intern_atom(n)
        # (The first g4-shell on a cold, busy machine can take longer than that.)
        shown = lambda: [c for c in getattr(root.get_full_property(A('_NET_CLIENT_LIST'), Xatom.WINDOW), 'value', [])
                         if A('_NET_WM_WINDOW_TYPE_DOCK') in getattr(d.create_resource_object('window', c).get_full_property(
                             A('_NET_WM_WINDOW_TYPE'), Xatom.ATOM), 'value', [])]
        for _ in range(60):
            if len(shown()) >= 2:
                break
            time.sleep(1)
        else:
            print('(no menu bar and Dock after a minute)')
        time.sleep(1)
        docks = []
        for c in (root.get_full_property(A('_NET_CLIENT_LIST'), Xatom.WINDOW) or type('', (), {'value': []})).value:
            w = d.create_resource_object('window', c)
            t = w.get_full_property(A('_NET_WM_WINDOW_TYPE'), Xatom.ATOM)
            if t and A('_NET_WM_WINDOW_TYPE_DOCK') in t.value:
                g = w.get_geometry()
                p = g.root.translate_coords(w, 0, 0) if False else w.translate_coords(root, 0, 0)
                s = w.get_full_property(A('_NET_WM_STRUT_PARTIAL'), Xatom.CARDINAL)
                docks.append(((-p.x, -p.y, g.width, g.height), list(s.value) if s else None))
        main = [m for m in monitors if m[5]][0]
        mw, mh, mx, my = main[1], main[2], main[3], main[4]
        bar = [g for g in docks if g[0][3] < 40]
        dock = [g for g in docks if g[0][3] >= 40]
        check(len(bar) == 1 and len(dock) == 1, '%s: a menu bar and a Dock: %r' % (name, docks))
        if bar:
            (bx, by, bw, bh), bs = bar[0]
            check((bx, by, bw) == (mx, my, mw), '%s: the menu bar across the main display: %r' % (name, (bx, by, bw, bh)))
            check(bs and bs[2] == my + bh and bs[8] == mx and bs[9] == mx + mw - 1, '%s: its room at the main display\'s top: %r' % (name, bs))
        if hide is not None:
            # (Hidden, it has no room of its own; with the other display off it may hide at that edge, too, and back again not.)
            room_now = lambda: next((list(s.value)[0 if side == 'left' else 1] for s in [d.create_resource_object('window', c).get_full_property(
                A('_NET_WM_STRUT_PARTIAL'), Xatom.CARDINAL) for c in shown()] if s and s.value[2] == 0), 0)
            far = mx if side == 'left' else d.screen().width_in_pixels - (mx + mw)
            has = lambda r, beyond: r - beyond > 40
            check(has(room_now(), far) == (not hide), '%s: %s: %r' % (name, 'it hides at the end of the screen' if hide else 'it stays where the other display begins', room_now()))
            if not hide:
                print('     the other display off, and on again')
                x('--output', 'DUMMY1', '--off', '--fb', '%dx%d' % (mw, mh)); time.sleep(4)
                check(not has(room_now(), 0), '%s: the other display off: now it hides: %r' % (name, room_now()))
                x(*cmd); time.sleep(4)
                check(has(room_now(), far), '%s: and with that display again it stays: %r' % (name, room_now()))
            return
        if dock:
            (dx, dy, dw, dh), ds = dock[0]
            check(mx <= dx and dx + dw <= mx + mw and my <= dy and dy + dh <= my + mh,
                  '%s: the Dock on the main display: %r' % (name, (dx, dy, dw, dh)))
            rh = d.screen().height_in_pixels
            rw = d.screen().width_in_pixels
            if side == 'bottom':
                check(ds and ds[3] >= rh - (my + mh) and ds[10] == mx and ds[11] == mx + mw - 1,
                      '%s: its room at the main display\'s foot, counted from the screen\'s: %r' % (name, ds))
            else:
                k, far = (0, mx) if side == 'left' else (1, rw - (mx + mw))
                room = ds[k] - far if ds else 0
                check(ds and 40 < room < 120 and ds[3] == 0 and ds[1 - k] == 0 and my <= ds[4 + 2 * k] and ds[5 + 2 * k] == my + mh - 1,
                      '%s: its room at the main display\'s %s, counted from the screen\'s: %r' % (name, side, ds))
        pm = root.get_full_property(A('_XROOTPMAP_ID'), Xatom.PIXMAP)
        if pm:
            g = d.create_resource_object('pixmap', pm.value[0]).get_geometry()
            check((g.width, g.height) == (d.screen().width_in_pixels, d.screen().height_in_pixels),
                  '%s: the wallpaper covers the whole screen: %dx%d' % (name, g.width, g.height))
        # g4-wm's zoom on the main display: between the menu bar and Dock.
        point = lambda m: subprocess.run(['xdotool', 'mousemove', str(m[3] + 300), str(m[4] + 300)], env=env)
        if side != 'bottom':
            point(main)             # (g4-wm opens a window on the pointer's display)
        z = start(['xterm', '-title', 'Zoomed', '-geometry', '40x10+%d+%d' % (mx + 100, my + 100)], env=env)
        procs.append(z)
        time.sleep(2.5)
        subprocess.run(['wmctrl', '-r', 'Zoomed', '-b', 'add,maximized_vert,maximized_horz'], env=env)
        time.sleep(1.5)
        geo = subprocess.run(['xdotool', 'search', '--name', 'Zoomed', 'getwindowgeometry'], env=env, capture_output=True, text=True).stdout
        print('     zoomed:', ' '.join(geo.split()))

        def zoomed(title):
            w = subprocess.run(['xdotool', 'search', '--name', title], env=env, capture_output=True, text=True).stdout.split()[-1]
            w = d.create_resource_object('window', int(w))
            g, p = w.get_geometry(), w.translate_coords(root, 0, 0)
            return -p.x, -p.y, g.width, g.height
        if side != 'bottom' and dock and dock[0][1]:
            zx, zy, zw, zh = zoomed('Zoomed')
            l, w = (mx + room, mw - room) if side == 'left' else (mx, mw - room)
            check(abs(zx - l) < 4 and 0 <= w - zw < 20 and my + mh - (zy + zh) < 24, '%s: a window over all its room is beside the Dock: %r' % (name, (zx, zy, zw, zh)))
            for o in [m for m in monitors if not m[5]]:
                point(o)
                procs.append(start(['xterm', '-title', 'Elsewhere', '-geometry', '40x10+%d+%d' % (o[3] + 100, o[4] + 100)], env=env))
                time.sleep(2.5)
                subprocess.run(['wmctrl', '-r', 'Elsewhere', '-b', 'add,maximized_vert,maximized_horz'], env=env)
                time.sleep(1.5)
                zx, zy, zw, zh = zoomed('Elsewhere')
                check(abs(zx - o[3]) < 4 and 0 <= o[1] - zw < 20, '%s: on the other display, over all of that: %r' % (name, (zx, zy, zw, zh)))
        subprocess.run(['import', '-window', 'root', T + '/%s.png' % name], env=env)
        print('     picture:', T + '/%s.png' % name)
        d.close()
    finally:
        stop_all(procs)
        if side != 'bottom':
            os.remove(place)        # (the other tests have the same home)
        time.sleep(1)


run_case('one', '1024x768', [('main', 1024, 768, 0, 0, True)])
run_case('short-main', '2304x1024', [('main', 1024, 768, 0, 0, True), ('second', 1280, 1024, 1024, 0, False)])
run_case('main-right', '2304x1024', [('second', 1280, 1024, 0, 0, False), ('main', 1024, 768, 1280, 0, True)])
run_case('tall-main', '2304x1024', [('main', 1280, 1024, 0, 0, True), ('second', 1024, 768, 1280, 0, False)])
two = [('main', 1024, 768, 0, 0, True), ('second', 1280, 1024, 1024, 0, False)]
run_case('side-outer', '2304x1024', two, 'left')
run_case('side-inner', '2304x1024', two, 'right')
run_case('side-right', '2304x1024', [('second', 1280, 1024, 0, 0, False), ('main', 1024, 768, 1280, 0, True)], 'left')
run_case('hide-outer', '2304x1024', two, 'left', True)
run_case('hide-inner', '2304x1024', two, 'right', False)
print('%d failed' % fails)
sys.exit(1 if fails else 0)
