# SPDX-License-Identifier: GPL-2.0-or-later
"""Two screens that nobody has arranged yet, at login (forge VM, Xorg's dummy driver): of different size, X's way of putting both
in the same place leaves the smaller one with a corner of the picture, so g4-settingsd puts them side by side, the main one first.
Of the same size they stay one picture; and an arrangement that's kept, or made some other way, is left as it is.
   python3 login_arrange.py SETTINGSD"""
import os, re, shutil, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from own_procs import start, stop_all

DAEMON = sys.argv[1]
T = os.environ.get('G4_ARRANGE_DIR', '/tmp/g4-arrange')
shutil.rmtree(T, ignore_errors=True); os.makedirs(T + '/run'); os.chmod(T + '/run', 0o700)
N = ':189'
HERE = os.path.dirname(os.path.abspath(__file__))
fails = 0


def xr(env, *a):
    return subprocess.run(['xrandr'] + list(a), env=env, capture_output=True, text=True).stdout


def places(env):
    """What each screen shows, and which is the main one: {'DUMMY0': '1600x1024+0+0', ...}, 'DUMMY0'"""
    out = {}; main = None
    for l in xr(env, '--current').splitlines():
        m = re.match(r'(DUMMY\d) connected (primary )?(\d+x\d+\+\d+\+\d+)?', l)
        if m and m.group(3):
            out[m.group(1)] = m.group(3)
            main = m.group(1) if m.group(2) else main
    return out, main


def case(what, set_, want, main, kept=None, env2={}):
    global fails
    home = T + '/home%d' % case.n; case.n += 1
    os.makedirs(home + '/.config/g4linux')
    env = dict(os.environ, DISPLAY=N, HOME=home, XDG_CONFIG_HOME=home + '/.config', XDG_RUNTIME_DIR=T + '/run', NO_AT_BRIDGE='1', LANG='C.UTF-8', **env2)
    if kept:
        with open(home + '/.config/g4linux/displays', 'w') as f:
            f.write(kept)
    xr(env, '--output', 'DUMMY0', '--off', '--output', 'DUMMY1', '--off', '--noprimary')
    xr(env, '--fb', '2560x1280', *set_)
    before = places(env)
    p = start([DAEMON], env=env, stdout=open(T + '/daemon.log', 'a'), stderr=subprocess.STDOUT)
    end = time.monotonic() + 20
    while time.monotonic() < end and places(env)[0] != want:
        time.sleep(.2)
    time.sleep(1.5)     # (and it stays so)
    got = places(env)
    ok = got[0] == want and (main is None or got[1] == main)
    print('%s %s: %s, main %s%s' % ('ok  ' if ok else 'FAIL', what, got[0], got[1], '' if ok else ' (wanted %s, main %s; before %s)' % (want, main, before)), flush=True)
    fails += not ok
    p.terminate(); p.wait()


case.n = 0
x = start(['Xorg', N, '-config', HERE + '/dummy.conf', '-noreset', '-nolisten', 'tcp', '-logfile', T + '/xorg.log'],
          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
E0 = dict(os.environ, DISPLAY=N)
for _ in range(100):
    if 'DUMMY0' in xr(E0, '--current'):
        break
    time.sleep(.1)
xr(E0, '--newmode', '1024x768_a', '65', '1024', '1048', '1184', '1344', '768', '771', '777', '806')
xr(E0, '--newmode', '1280x1024_a', '108', '1280', '1328', '1440', '1688', '1024', '1025', '1028', '1066')
for o in 'DUMMY0', 'DUMMY1':
    for m in '1024x768_a', '1280x1024_a':
        xr(E0, '--addmode', o, m)
both = lambda a, b, at='0x0': ('--output', 'DUMMY0', '--mode', a + '_a', '--pos', '0x0', '--output', 'DUMMY1', '--mode', b + '_a', '--pos', at)
case('different sizes, no main one', both('1280x1024', '1024x768'), {'DUMMY0': '1280x1024+0+0', 'DUMMY1': '1024x768+1280+0'}, 'DUMMY0')
case('different sizes, the second is the main one', both('1280x1024', '1024x768') + ('--primary',), {'DUMMY0': '1280x1024+1024+0', 'DUMMY1': '1024x768+0+0'}, 'DUMMY1')
case('different sizes, the second is built in', both('1280x1024', '1024x768'), {'DUMMY0': '1280x1024+1024+0', 'DUMMY1': '1024x768+0+0'}, 'DUMMY1', env2={'G4_SETTINGS_BUILTIN': 'DUMMY1'})
case('the same size: one picture on both', both('1024x768', '1024x768'), {'DUMMY0': '1024x768+0+0', 'DUMMY1': '1024x768+0+0'}, None)
case('one below the other already', both('1280x1024', '1024x768', '0x0')[:-1] + ('1280x100',), {'DUMMY0': '1280x1024+0+0', 'DUMMY1': '1024x768+1280+100'}, None)
case('an arrangement that was kept', both('1280x1024', '1024x768'), {'DUMMY0': '1280x1024+1024+0', 'DUMMY1': '1024x768+0+0'}, 'DUMMY0',
     kept='[Screens DUMMY0 DUMMY1]\nprimary=DUMMY0\nDUMMY0=1280x1024+1024+0\nDUMMY1=1024x768+0+0\n')
stop_all([x])
print('%d failed' % fails)
sys.exit(fails != 0)
