#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""own-functions.py [ROOT] [PACKAGE...]: may a package's libraries be bound to their own functions (forge/portage/env/bind-own-functions.conf)?

Not if one of them leaves a function open to be replaced (a weak one), if another program or library of the system has a function of the same
name, or if a program has such a function's address as a fixed one of its own. Looks through every program and library of ROOT (default: the build root), for
the packages that have the setting or for those named. Says too whether the libraries there are linked so already. In the forge VM, a minute."""
import collections, glob, os, re, struct, subprocess, sys

HERE = os.path.dirname(os.path.realpath(__file__))
root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.environ.get("G4_WORK", os.path.expanduser("~/work")), "buildroot-ppc")
packages = sys.argv[2:]
if not packages:
    for path in glob.glob(HERE + "/../../forge/portage/package.env/*"):
        packages += [f[0] for f in (line.split("#")[0].split() for line in open(path)) if "bind-own-functions.conf" in f[1:]]


def symbols(path):
    """(name, kind, binding, value, defined here) of each name a file deals in."""
    text = subprocess.run(["readelf", "--dyn-syms", "-W", path], capture_output=True, text=True, errors="replace").stdout
    for f in (line.split() for line in text.splitlines()):
        if len(f) >= 8 and f[0].rstrip(":").isdigit():
            yield f[7].split("@")[0], f[3], f[4], int(f[1], 16), f[6] != "UND"


def elf(path):
    """2: a program at a fixed address, 3: a library or any other program, 0: neither, of the G4's kind."""
    try:
        with open(path, "rb") as f:
            head = f.read(20)
    except OSError:
        return 0
    return struct.unpack(">H", head[16:18])[0] if len(head) == 20 and head[:6] == b"\x7fELF\1\2" else 0


own, theirs, bad = {}, set(), 0
for package in packages:
    found = [d for d in glob.glob("%s/var/db/pkg/%s-[0-9]*" % (root, glob.escape(package)))]
    if not found:
        sys.exit("%s isn't installed in %s" % (package, root))
    for line in open(found[0] + "/CONTENTS"):
        f = line.split()
        if f[0] != "obj" or not re.search(r"\.so(\.|$)", f[1]) or elf(root + f[1]) != 3:
            continue
        theirs.add(f[1])
        byname, weak = 0, []
        for name, kind, binding, _, here in symbols(root + f[1]):
            if here and kind in ("FUNC", "IFUNC"):
                own.setdefault(name, f[1])
                if binding == "WEAK":
                    weak.append(name)
        for line in subprocess.run(["readelf", "-rW", root + f[1]], capture_output=True, text=True).stdout.splitlines():
            r = line.split()
            byname += len(r) >= 5 and r[2].startswith("R_PPC") and own.get(r[4].split("@")[0]) == f[1]
        print("%s: %s" % (f[1], "its own functions are looked up %d times" % byname if byname else "bound to its own functions"))
        if weak:
            print("FAILED: %s leaves these to be replaced: %s" % (f[1], ", ".join(weak)))
            bad = 1
files, again = 0, collections.defaultdict(list)
for folder, _, names in os.walk(root + "/usr"):
    for path in (os.path.join(folder, n) for n in names):
        short = path[len(root):]
        if os.path.islink(path) or short in theirs or short.startswith("/usr/src/"):
            continue
        kind = elf(path)
        if kind not in (2, 3):
            continue
        files += 1
        for name, _, _, value, here in symbols(path):
            if name in own and (here or (kind == 2 and value)):
                again[short].append(name)
print("%d functions of %d libraries, against %d programs and libraries" % (len(own), len(theirs), files))
for short, names in sorted(again.items()):
    print("FAILED: %s has %d of the same name: %s" % (short, len(names), ", ".join(sorted(names)[:5])))
    bad = 1
if not own or files < 1000:
    sys.exit("FAILED: that isn't a whole system")
print("FAILED" if bad else "== passed")
sys.exit(bad)
