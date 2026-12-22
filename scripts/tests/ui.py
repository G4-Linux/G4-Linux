#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Drives a program's window by what its controls are called, not where they are, for tests.

Controls are found through the accessibility bus (as a screen reader finds them: by their own
name, or their caption's), and then used with the real pointer and keyboard (xdotool), at the
place they are on the screen now, so a control that is covered, hidden or off the screen fails
as it would for a person.

  ui.py APP click ROLE NAME          click it (a push button, check box, radio button, list item...)
  ui.py APP slide NAME FRACTION      click a slider's trough that far along (0 to 1)
  ui.py APP drag NAME FROM TO        drag its knob, the button held down all the way
  ui.py APP choose NAME ITEM         open a pop-up and choose an item
  ui.py APP focus ROLE NAME          give it the keyboard, by clicking (an entry) or asking for it
  ui.py APP at ROLE NAME             print where its middle is
  ui.py APP state ROLE NAME          print "on" or "off" (checked, selected), or a slider's value
  ui.py APP tree [ALL]               list the controls showing (ALL: and those hidden)

APP is the program's accessible name (g4-settings). NAME matches exactly, else as a beginning.
Ends with 1, saying what was there, if the control isn't showing within five seconds (half a minute
while there's none of its kind at all, as in a program that's just starting)."""
import subprocess
import sys
import time

import gi
gi.require_version("Atspi", "2.0")
from gi.repository import Atspi  # noqa: E402

S = Atspi.StateType
Atspi.set_timeout(8000, 20000)  # (a busy machine: its own are 0.8 s, and 15 s as a program starts)


def die(text):
    print("ui.py: " + text, file=sys.stderr)
    sys.exit(1)


def app(name):
    # (the newest with a window: one that has just ended may be listed still)
    desk = Atspi.get_desktop(0)
    for i in reversed(range(desk.get_child_count())):
        a = desk.get_child_at_index(i)
        try:
            if a and a.get_name() == name and a.get_child_count() > 0:
                return a
        except Exception:  # (ended meanwhile)
            continue
    return None


def role(o):
    """Its role; at-spi2 2.54 and later call a push button a button."""
    r = o.get_role_name()
    return "push button" if r == "button" else r


def names(o):
    """Its own name, then its caption's (without the colon)."""
    out = [o.get_name() or ""]
    for r in o.get_relation_set() or []:
        if r.get_relation_type() == Atspi.RelationType.LABELLED_BY:
            for i in range(r.get_n_targets()):
                out.append((r.get_target(i).get_name() or "").rstrip(":"))
    return [n for n in out if n]


def walk(o, hidden=False, depth=0):
    if o is None or depth > 40:
        return
    st = o.get_state_set()
    if not hidden and depth > 1 and not st.contains(S.SHOWING) and o.get_role_name() not in ("menu", "window"):
        return
    yield o, depth
    # (a list with hundreds of rows is walked whole; tests keep theirs short)
    for i in range(o.get_child_count()):
        yield from walk(o.get_child_at_index(i), hidden, depth + 1)


def find(name, kind, want, showing=True, wait=5.0):
    end = time.time() + wait
    seen = set()
    while True:
        a = app(name)
        loose = None
        for o, _ in walk(a, hidden=not showing) if a else ():
            r = role(o)
            if kind and r != kind:
                continue
            for n in names(o):
                seen.add("“%s”" % n)
                if n == want:
                    return o
                if n.startswith(want) and loose is None:
                    loose = o
        if loose is not None:
            return loose
        if time.time() > (end if seen else end + 25):   # (nothing at all: a program that's starting, on a busy machine)
            die("no %s “%s” showing in %s; of those there are: %s" % (kind or "control", want, name, ", ".join(sorted(seen)) or "nothing"))
        time.sleep(.2)


def box(o):
    e = o.get_component_iface().get_extents(Atspi.CoordType.SCREEN)
    return e.x, e.y, e.width, e.height


def click(x, y):
    subprocess.run(["xdotool", "mousemove", str(int(x)), str(int(y)), "sleep", ".05", "click", "1"], check=True)


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return
    name, what, args = sys.argv[1], sys.argv[2], sys.argv[3:]
    if what == "tree":
        for o, d in walk(app(name), hidden=bool(args)):
            print("  " * d + role(o), " | ".join(names(o)), box(o) if o.get_component_iface() else "")
    elif what in ("click", "at", "focus", "state"):
        o = find(name, args[0], args[1])
        x, y, w, h = box(o)
        # (a check box as wide as its row: its words are at the start)
        mx = x + (min(w, 40) if args[0] in ("check box", "radio button") else w) / 2
        if what == "at":
            print(int(mx), int(y + h / 2))
        elif what == "state":
            v = o.get_value_iface()
            st = o.get_state_set()
            print(round(v.get_current_value(), 3) if v else "on" if st.contains(S.CHECKED) or st.contains(S.SELECTED) else "off")
        elif what == "focus" and args[0] not in ("text", "password text"):
            o.get_component_iface().grab_focus()
        else:
            if not o.get_state_set().contains(S.SENSITIVE):
                die("%s “%s” is dimmed" % tuple(args[:2]))
            click(mx, y + h / 2)
    elif what == "slide":
        x, y, w, h = box(find(name, "slider", args[0]))
        # The trough's middle: GTK's marks and the knob's half width aside.
        click(x + 9 + (w - 18) * float(args[1]), y + min(h, 20) / 2)
    elif what == "drag":
        x, y, w, h = box(find(name, "slider", args[0]))
        a, b = (x + 9 + (w - 18) * float(f) for f in args[1:3])
        cy = str(int(y + min(h, 20) / 2))
        cmd = ["xdotool", "mousemove", str(int(a)), cy, "mousedown", "1", "sleep", ".2"]
        for i in range(1, 13):
            cmd += ["mousemove", str(int(a + (b - a) * i / 12)), cy, "sleep", ".08"]
        subprocess.run(cmd + ["sleep", ".3", "mouseup", "1"], check=True)
    elif what == "choose":
        o = find(name, "combo box", args[0])
        x, y, w, h = box(o)
        click(x + w / 2, y + h / 2)
        time.sleep(.5)
        # (its own item: another pop-up may have one of the same name)
        own = [c for c, _ in walk(o, hidden=True) if role(c) == "menu item" and args[1] in names(c)]
        i = own[0] if own else find(name, "menu item", args[1])
        x, y, w, h = box(i)
        click(x + w / 2, y + h / 2)
    else:
        die("what is “%s”?" % what)


main()
