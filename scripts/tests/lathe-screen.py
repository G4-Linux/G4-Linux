#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Lathe as a screen reader, a keyboard and a mouse meet it: over the real accessibility bus, and
# with xdotool's keys and drags. scripts/tests/lathe.sh runs it (its group "screen"), on a screen
# with g4-wm and a session bus of its own.
#   lathe-screen.py G4-LATHE FOLDER
import sys, time, subprocess, os, signal
import gi
gi.require_version('Atspi', '2.0')
from gi.repository import Atspi, GLib
bad = 0
def ok(name, got, want):
    global bad
    if got == want: print('ok   ' + name)
    else: bad += 1; print('FAIL %s: got %r, wanted %r' % (name, got, want))
def find(o, d=0):
    if o.get_role() == Atspi.Role.TEXT and o.get_state_set().contains(Atspi.StateType.MULTI_LINE) and \
       o.get_state_set().contains(Atspi.StateType.SHOWING): return o
    for i in range(min(o.get_child_count(), 200)):
        c = o.get_child_at_index(i)
        r = c and find(c, d + 1)
        if r: return r
events = []
def spin(t=0.6):
    c = GLib.MainContext.default(); end = time.time() + t
    while time.time() < end:
        if not c.iteration(False): time.sleep(0.01)
def soon(name, get, want, t=12):
    end = time.time() + t       # (a busy machine is given time)
    while get() != want and time.time() < end: spin(0.2)
    ok(name, get(), want)
ed = None
folder = sys.argv[2]
path = os.path.join(folder, 'access.txt')
others = [os.path.join(folder, n) for n in ('two.txt', 'three.txt')]
for o in others: open(o, 'w').write('x\n')
text = 'one two\nthrée four\n\n\tlast_word x'
open(path, 'w').write(text)
# (letters with accents on the keyboard itself: xdotool's own way of making them is too quick for a busy machine)
subprocess.run(['setxkbmap', 'us', '-variant', 'intl'])
p = subprocess.Popen(sys.argv[1].split() + others + [path], start_new_session=True)
try:
    Atspi.init()
    L = Atspi.EventListener.new(lambda e: ed and e.source == ed and events.append((e.type, e.detail1, e.detail2, e.any_data if isinstance(e.any_data, str) else None)))
    for t in ('object:text-changed', 'object:text-caret-moved', 'object:text-selection-changed'): L.register(t)
    for i in range(60):
        spin(0.5)
        desk = Atspi.get_desktop(0)
        for k in range(desk.get_child_count()):
            a = desk.get_child_at_index(k)
            if a and a.get_name() == 'g4-lathe':   # (the bus is ours alone)
                app_, ed = a, find(a)
        if ed: break
    if not ed: print('FAIL the editor is not on the accessibility bus'); sys.exit(1)
    T, G, B = Atspi.Text, Atspi.TextGranularity, Atspi.TextBoundaryType
    n = len(text)
    s = ed.get_state_set()
    ok('name', ed.get_name(), os.path.basename(path))
    ok('states', [s.contains(getattr(Atspi.StateType, k)) for k in ('EDITABLE', 'FOCUSABLE', 'FOCUSED', 'SELECTABLE_TEXT')], [True] * 4)
    ok('character count', T.get_character_count(ed), n)
    ok('all text', T.get_text(ed, 0, n), text)
    ok('to the end (-1)', T.get_text(ed, 8, -1), text[8:])
    ok('every single character', ''.join(T.get_text(ed, i, i + 1) for i in range(n)), text)
    ok('backwards too', ''.join(T.get_text(ed, i, i + 1) for i in reversed(range(n))), text[::-1])
    def at(o, g):
        r = T.get_string_at_offset(ed, o, g); return (r.content, r.start_offset, r.end_offset)
    ok('line at offset', at(10, G.LINE), ('thrée four\n', 8, 19))
    ok('empty line', at(19, G.LINE), ('\n', 19, 20))
    ok('last line, at its end', at(n, G.LINE), ('\tlast_word x', 20, 32))
    ok('word at offset', at(10, G.WORD), ('thrée ', 8, 14))
    ok('letter at offset', at(10, G.CHAR), ('r', 10, 11))
    r = T.get_text_after_offset(ed, 10, B.LINE_START); ok('line after', (r.content, r.start_offset), ('\n', 19))
    r = T.get_text_before_offset(ed, 10, B.LINE_START); ok('line before', (r.content, r.start_offset), ('one two\n', 0))
    ok('cursor at the top', T.get_caret_offset(ed), 0)
    T.set_caret_offset(ed, 13); spin()
    soon('cursor put after thrée', lambda: T.get_caret_offset(ed), 13)
    ok('and told', ('object:text-caret-moved', 13) in [(e[0], e[1]) for e in events], True)
    T.set_selection(ed, 0, 8, 13); T.add_selection(ed, 8, 13); spin()
    r = T.get_selection(ed, 0); ok('selection', (T.get_n_selections(ed), r.start_offset, r.end_offset), (1, 8, 13))
    ok('selection told', any(e[0].startswith('object:text-selection-changed') for e in events), True)
    a = T.get_character_extents(ed, 0, Atspi.CoordType.SCREEN); b = T.get_character_extents(ed, 9, Atspi.CoordType.SCREEN)
    ok('second line, second letter: below and to the right', (b.y - a.y == a.height, b.x - a.x == a.width), (True, True))
    ok('offset at a point', T.get_offset_at_point(ed, b.x + 2, b.y + 4, Atspi.CoordType.SCREEN), 9)
    del events[:]
    # the real keyboard types over the selection
    subprocess.run(['xdotool', 'type', 'x']); spin(1)
    soon('typed over', lambda: T.get_text(ed, 0, -1), text[:8] + 'x' + text[13:])
    ch = [(e[0].split(':')[2], e[1], e[2], e[3]) for e in events if 'text-changed' in e[0]]
    ok('told what went and what came', ch, [('delete', 8, 5, 'thrée'), ('insert', 8, 1, 'x')])
    del events[:]
    subprocess.run(['xdotool', 'key', 'super+z']); spin(1)
    soon('undo: text', lambda: T.get_text(ed, 0, -1), text)
    ok('undo: count', T.get_character_count(ed), n)
    soon('undo: told', lambda: sorted((e[0].split(':')[2], e[1], e[2]) for e in events if 'text-changed' in e[0]), sorted([('delete', 8, 1), ('insert', 8, 5)]))
    # keys that make one letter together: a dead key, then a code point typed out
    T.set_caret_offset(ed, 0); spin()
    subprocess.run(['xdotool', 'key', 'dead_acute', 'e']); spin(1)
    subprocess.run(['xdotool', 'key', 'ctrl+shift+u', '2', '6', '3', 'a', 'space']); spin(1)
    soon('composed letters', lambda: T.get_text(ed, 0, -1), 'é☺' + text)
    subprocess.run(['xdotool', 'key', 'super+z']); subprocess.run(['xdotool', 'key', 'super+z']); spin(1)
    soon('and undone', lambda: T.get_text(ed, 0, -1), text)
    # the tabs, dragged by the mouse
    def tabs(o=None, out=None):
        out = [] if out is None else out
        o = o or app_
        if o.get_role() == Atspi.Role.PAGE_TAB: out.append(o)
        for i in range(min(o.get_child_count(), 200)):
            c = o.get_child_at_index(i)
            if c: tabs(c, out)
        return out
    def name(t):
        if t.get_name(): return t.get_name()
        for i in range(t.get_child_count()):
            r = name(t.get_child_at_index(i))
            if r: return r
        return ''
    def order(): return [(name(t), t) for t in tabs() if t.get_state_set().contains(Atspi.StateType.SHOWING)]
    def mid(t):
        r = t.get_extents(Atspi.CoordType.SCREEN); return r.x + r.width // 2, r.y + r.height // 2
    def drag(a, b):
        run = lambda *k: subprocess.run(['xdotool'] + [str(x) for x in k])
        run('mousemove', *a, 'mousedown', 1); spin(0.3)
        for i in range(1, 11):
            run('mousemove', a[0] + (b[0] - a[0]) * i // 10, a[1] + (b[1] - a[1]) * i // 10); spin(0.08)
        spin(0.3); run('mouseup', 1); spin(1)
    o = order()
    soon('three tabs', lambda: [n for n, t in o], ['two.txt', 'three.txt', 'access.txt'])
    if len(o) == 3:
        x, y = mid(o[2][1]); r = o[2][1].get_extents(Atspi.CoordType.SCREEN)
        drag(mid(o[0][1]), (r.x + r.width - 8, y))
        soon('the first dragged to the end', lambda: [n for n, t in order()], ['three.txt', 'access.txt', 'two.txt'])
        subprocess.run(['xdotool', 'key', 'super+backslash']); spin(1)
        soon('split: one more, on the right', lambda: len(order()), 4); o = order()
        drag(mid(o[0][1]), mid(o[-1][1])); o2 = order()
        ok('a tab dragged to the other side', [len(o2), sorted(n for n, t in o2) == sorted(n for n, t in o),
           sum(t.get_extents(Atspi.CoordType.SCREEN).x >= o[-1][1].get_extents(Atspi.CoordType.SCREEN).x - 200 for n, t in o2) >= 2], [4, True, True])
        subprocess.run(['xdotool', 'type', 'Q']); spin(1)
        subprocess.run(['xdotool', 'key', 'super+s']); spin(1)
        soon('typing goes to the tab that was dragged', lambda: 'Q' in open(others[1]).read(), True)
    ok('still running', p.poll(), None)
finally:
    if p.poll() is None: os.killpg(p.pid, signal.SIGTERM)
print('%d failed' % bad)
sys.exit(bad > 0)
