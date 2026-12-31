#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A part of update-image.sh: g4-update-image, killed or out of room at a chosen moment.

  update-image-break.py TOOL kill N ARGUMENT...     killed (SIGKILL) as the journal's step N begins, or halfway through it
  update-image-break.py TOOL wait N FILE ARGUMENT...  stops as step N begins, makes FILE, and waits to be killed (as the power goes)
                                                    (N is negative: as the new file -N is written, long before there's a journal)
  update-image-break.py TOOL tell N ARGUMENT...     goes on to its end, and says "TURN 1 CUT ..." at the moments the power may go: step (as step N begins), menu (GRUB's
                                                    new menu has just taken its place), kernels (an older one is half gone), lists (the first of them is made)
  update-image-break.py TOOL full N ARGUMENT...     from step N on the disk is full until the spare room is given back
  update-image-break.py TOOL noroom 0 ARGUMENT...   doesn't look first whether there's room: another program fills the disk after that
  update-image-break.py TOOL steps ARGUMENT...      says how many steps there were
  update-image-break.py TOOL times ARGUMENT...      ... and how long each part took
With BARE=1 it stops short of the system's lists and g4-setup, which take minutes in an emulator: only the files, the database and the revision.
"""
import errno
import importlib.machinery
import importlib.util
import os
import signal
import sys
import time

tool, what = sys.argv[1:3]
loader = importlib.machinery.SourceFileLoader("image", tool)
image = importlib.util.module_from_spec(importlib.util.spec_from_loader("image", loader))
image.__file__ = tool
sys.dont_write_bytecode = True
loader.exec_module(image)
os.umask(0o022)
at = float(sys.argv[3]) if what not in ("steps", "times") else 0
args = sys.argv[3 if what in ("steps", "times") else 5 if what == "wait" else 4:]
count, really = 0, image.take


def take(step):
    global count
    count += 1
    if what == "kill" and count >= at > 0:
        if at % 1 and step[0] in ("entry", "unentry", "dir", "ren"):
            # Halfway: the old entry is gone or partly gone, the folder has no owner yet.
            if step[0] in ("entry", "unentry"):
                d = f"{image.VDB}/{step[-1]}"
                for n in sorted(os.listdir(d))[::2] if os.path.isdir(d) else ():
                    os.unlink(f"{d}/{n}")
            elif step[0] == "dir" and not os.path.isdir(step[1]):
                os.mkdir(step[1], 0o700)
        os.kill(os.getpid(), signal.SIGKILL)
    if what == "wait" and count >= at > 0:
        gone()
    if what == "tell" and count == at:
        tell("step")
    if what == "tell" and old and step[0] == "del":
        old.append(step)
        len(old) != 3 or tell("kernels")
    if what == "full" and count >= at and image.look(image.HOME + "/spare"):
        raise OSError(errno.ENOSPC, "No space left on device")
    really(step)


old = []


def tell(where):
    print(f"TURN 1 CUT {where}", flush=True)
    time.sleep(1)                                       # (who's listening needs a moment to stop the Mac there)


def gone():
    if what == "wait":
        open(sys.argv[4], "w").close()
        time.sleep(600)
    os.kill(os.getpid(), signal.SIGKILL)


image.take = take
if what == "tell":
    replace, old_kernels, make_list = os.replace, image.old_kernels, image.make_list

    def replaced(a, b):
        replace(a, b)
        if b.endswith("/grub.cfg") and not old:
            tell("menu")

    def goes(j):
        old.append("begins")
        old_kernels(j)

    def lists(name):
        "lists" in old or tell("lists")
        old.append("lists")
        make_list(name)
    os.replace, image.old_kernels, image.make_list = replaced, goes, lists
if at < 0:
    left, fchmod = -at, os.fchmod

    def counted(fd, mode):                              # (each new file is given its mode once it's written)
        global left
        left -= 1
        if left <= 0:
            gone()
        fchmod(fd, mode)
    os.fchmod = counted
if os.environ.get("BARE"):
    image.make_list = image.like_portage = lambda *a: None
    image.new_kernel = lambda j: True
    image.after = lambda: None
if what == "noroom":
    image.room = lambda *a: None
if what == "times":
    def timed(where, name, words):
        f = getattr(where, name)

        def g(*a, **k):
            t = time.monotonic()
            r = f(*a, **k)
            print(f"{time.monotonic() - t:7.1f} s  {words}{' ' + a[0] if name == 'make_list' else ''}", flush=True)
            return r
        setattr(where, name, g)
    for where, name, words in ((image, "read_list", "the list is read"), (image.Plan, "packages", "whether the packages fit"), (image.Plan, "files", "whether the files do"),
                               (image.Plan, "gone", "and those that go"), (image, "stage", "unpacked and written"), (image, "flush", "all on the disk"),
                               (image, "write_journal", "the journal"), (image, "new_kernel", "the new kernel's modules, GRUB's menu"), (image, "old_kernels", "the old kernels"), (image, "make_list", "made again:"), (image, "like_portage", "settings' descriptions, theme, /Applications"),
                               (image, "go_on", "everything from the first file that changes place")):
        timed(where, name, words)
try:
    code = image.main(args)
except image.Not as e:
    print(e); code = 3
except image.Cannot as e:
    print(e); code = 4
print(f"steps={count}")
sys.exit(code)
