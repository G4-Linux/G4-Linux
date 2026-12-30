#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""ready-fade.py: a part of ready-fade.sh.
  window WxH TITLE           a plain window that waits (_G4_WAITING). It reads lines: "colour RRGGBB" draws it again in that
                             colour, "come" takes its mark off, "gone" ends it; and says "ready" and "done".
  panel W RRGGBB             a panel W pixels wide at the screen's left edge, in that colour: other windows keep off it
  look BEFORE AFTER DIR X,Y,W,H [not=RRGGBB] [slow] [but=X,Y,W,H]...
                             the pictures in DIR (ready-fade.c), between the screen before and after: is it a fade, there and
                             nowhere else? (slow: the effects are slowed down, so there must be pictures on the way.) Prints what isn't, and at the end how many there were; 1 if anything wasn't.
  itself BEFORE AFTER DIR X,Y,W,H   the same with pictures spoilt on purpose, each of which must be found out."""
import glob, os, sys
import numpy as np
from PIL import Image

EDGE = 64          # its shadow, round it
ALIKE = 6          # as near as rounding and the shadow's dither come


def picture(name):
    return np.asarray(Image.open(name).convert('RGB')).astype(np.int16)


def round_about(p, reach, which):
    """The least (np.minimum) or the most (np.maximum) of all that's within reach of each place, across and down."""
    for axis in (0, 1):
        p = np.pad(p, [(reach, reach) if a == axis else (0, 0) for a in range(p.ndim)], mode='edge')
        have, want = 1, 2 * reach + 1
        while have < want:
            step, n = min(have, want - have), p.shape[axis]
            p = which(p.take(range(0, n - step), axis), p.take(range(step, n), axis))
            have += step
    return p


def bounds(before, after, reach):
    """The darkest and the lightest that each place may be: as before or as after, or as near it as the window's growing moves it."""
    return (np.minimum(round_about(before, reach, np.minimum), round_about(after, reach, np.minimum)) - ALIKE,
            np.maximum(round_about(before, reach, np.maximum), round_about(after, reach, np.maximum)) + ALIKE)


KNOWN = {}


def look(before, after, frames, rect, never=None, but=(), slow=True):
    """What's wrong with these pictures as a fade from before to after, the window at rect."""
    x, y, w, h = rect
    H, W = before.shape[:2]
    wrong = []
    if not frames:
        return ['no pictures']
    away = np.ones((H, W), bool)
    away[max(0, y - EDGE):y + h + EDGE, max(0, x - EDGE):x + w + EDGE] = False
    for bx, by, bw, bh in but:
        away[max(0, by):by + bh, max(0, bx):bx + bw] = False
    near = np.zeros((H, W), bool)
    near[max(0, y - EDGE):y + h + EDGE, max(0, x - EDGE):x + w + EDGE] = True
    for bx, by, bw, bh in but:
        near[max(0, by):by + bh, max(0, bx):bx + bw] = False
    if rect not in KNOWN:
        KNOWN[rect] = bounds(before, after, 2 + max(w, h) // 20)
    lo, hi = KNOWN[rect]
    # How far each has come: its middle, where the growing window is all along
    mid = np.zeros((H, W), bool)
    mid[y + h // 8:y + h - h // 8, x + w // 8:x + w - w // 8] = True
    mid &= near
    d = (after - before)[mid].astype(float)
    whole = (d * d).sum()
    last = 0.0
    come = []
    for i, f in enumerate(frames):
        n = int((np.abs(f - before).max(axis=2)[away] > ALIKE).sum())
        if n:
            wrong.append('picture %d: %d pixels changed away from the window' % (i, n))
        n = int((((f < lo) | (f > hi)).any(axis=2) & near).sum())
        if n > w * h // 500:
            wrong.append('picture %d: %d pixels that are neither what was there nor the window' % (i, n))
        if never is not None:
            n = int((np.abs(f - np.array(never)).max(axis=2) < 40).sum())
            if n:
                wrong.append('picture %d: %d pixels of the old picture' % (i, n))
        a = float(((f - before)[mid] * d).sum() / whole) if whole else 1.0
        come.append(a)
        if a < last - 0.03:
            wrong.append('picture %d: less of it (%.2f) than in the one before (%.2f)' % (i, a, last))
        last = max(last, a)
    shown = [a for a in come if a > 0.02]
    # (At the effects' own speed, a fifth of a second, a busy machine may draw no more than two or three.)
    if slow and (not shown or shown[0] > 0.7):
        wrong.append('no fade: the first picture with it has %.2f of it' % (shown[0] if shown else 0))
    if slow and len([a for a in shown if a < 0.98]) < 3:
        wrong.append('no fade: %d pictures on the way' % len([a for a in shown if a < 0.98]))
    n = int((np.abs(frames[-1] - after).max(axis=2)[near] > ALIKE).sum())
    if n > w * h // 500:
        wrong.append('the last picture is not what stays: %d pixels' % n)
    look.come = come
    return wrong


def numbers(s):
    return tuple(int(n) for n in s.split(','))


def main_look(a, itself):
    before, after, rect = picture(a[0]), picture(a[1]), numbers(a[3])
    names = sorted(glob.glob(a[2] + '/*.ppm'))
    frames = [picture(f) for f in names]
    when = [int(f.rsplit('-', 1)[1][:-4]) for f in names]
    never, but, slow = None, [], False
    for o in a[4:]:
        if o == 'slow':
            slow = True
            continue
        k, v = o.split('=')
        if k == 'not':
            never = tuple(int(v[i:i + 2], 16) for i in (0, 2, 4))
        else:
            but.append(numbers(v))
    if not itself:
        wrong = look(before, after, frames, rect, never, but, slow)
        for l in wrong[:6]:
            print('      ' + l)
        print('%d pictures, so much of it at so many ms: %s' % (len(frames), ' '.join('%.2f@%d' % (c, t - when[0]) for c, t in zip(look.come, when))), file=sys.stderr)
        return 1 if wrong else 0
    x, y, w, h = rect
    k = next(i for i, c in enumerate((look(before, after, frames, rect), look.come)[1]) if c > 0.2)
    first = max(0, k - 3)
    frames, k = frames[first:k + 6] + frames[-1:], k - first      # (enough to see each, and sooner)
    if look(before, after, frames, rect):
        print('not a fade before it was spoilt')
        return 1
    def spoilt(change):
        fs = [f.copy() for f in frames]
        change(fs)
        return bool(look(before, after, fs, rect, None, but))
    def white(fs): fs[k][y:y + h, x:x + w] = 255
    def black(fs): fs[k][y:y + h, x:x + w] = 0
    def whole(fs): fs[max(0, k - 2)] = after.copy()
    def moved(fs): fs[k][:, :] = before; fs[k][y:y + h, max(0, x - 200):max(0, x - 200) + w] = fs[k + 1][y:y + h, x:x + w]
    def at_once(fs): fs[:] = [after.copy() for _ in fs]
    bad = [n for n, c in (('white', white), ('black', black), ('all of it, then less', whole), ('elsewhere', moved), ('at once', at_once)) if not spoilt(c)]
    print('not found out: ' + ', '.join(bad) if bad else 'all found out')
    return 1 if bad else 0


def main_panel(wide, colour):
    from Xlib import X, Xatom, display
    d = display.Display()
    s = d.screen()
    win = s.root.create_window(0, 0, int(wide), s.height_in_pixels, 0, s.root_depth, X.InputOutput, X.CopyFromParent,
                               background_pixel=int(colour, 16))
    win.set_wm_name('Panel')
    win.change_property(d.intern_atom('_NET_WM_WINDOW_TYPE'), Xatom.ATOM, 32, [d.intern_atom('_NET_WM_WINDOW_TYPE_DOCK')])
    win.change_property(d.intern_atom('_NET_WM_STRUT_PARTIAL'), Xatom.CARDINAL, 32,
                        [int(wide), 0, 0, 0, 0, s.height_in_pixels - 1, 0, 0, 0, 0, 0, 0])
    win.map()
    d.sync()
    while True:
        d.next_event()


def main_window(size, title):
    from Xlib import X, Xatom, Xutil, display
    d = display.Display()
    s = d.screen()
    w, h = (int(n) for n in size.split('x'))
    win = s.root.create_window(0, 0, w, h, 0, s.root_depth, X.InputOutput, X.CopyFromParent, background_pixel=0xff0000,
                               event_mask=X.StructureNotifyMask)
    win.set_wm_name(title)
    win.set_wm_class(title.lower(), title)
    win.set_wm_normal_hints(flags=Xutil.PMinSize, min_width=w, min_height=h)
    mark = d.intern_atom('_G4_WAITING')
    win.change_property(mark, Xatom.CARDINAL, 32, [1])
    win.map()
    d.sync()
    print('0x%x' % win.id, flush=True)
    for line in sys.stdin:
        word = line.split()
        if word[0] == 'colour':
            win.change_attributes(background_pixel=int(word[1], 16))
            win.clear_area()
        elif word[0] == 'come':
            win.delete_property(mark)
        elif word[0] == 'gone':
            win.destroy()
            d.sync()
            print('done', flush=True)
            return 0
        d.sync()
        print('done', flush=True)
    return 0


if __name__ == '__main__':
    if sys.argv[1:2] == ['window'] and len(sys.argv) == 4:
        sys.exit(main_window(sys.argv[2], sys.argv[3]))
    if sys.argv[1:2] == ['panel'] and len(sys.argv) == 4:
        sys.exit(main_panel(sys.argv[2], sys.argv[3]))
    if sys.argv[1:2] in (['look'], ['itself']) and len(sys.argv) >= 6:
        sys.exit(main_look(sys.argv[2:], sys.argv[1] == 'itself'))
    print(__doc__)
    sys.exit(2)
