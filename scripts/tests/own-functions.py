#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""own-functions.py [ROOT] [PACKAGE...]: may a package's libraries be bound to their own functions (forge/portage/env/bind-own-functions.conf)?

Not if something is meant to put its own in the place of one of them. So this fails if a library leaves a function open for that (a weak one), if a
program or library that can be in one process with it has a function of the same name, or if a program has the address of one as a fixed one of its own.
Data mustn't be bound: a program may have its own copy of it. Unless the package's settings say -Bsymbolic: then its data is bound too, and this fails
if a program or another library has a variable of the same name (a program at a fixed address that uses a library's variable has its own copy of it). Two things are allowed: names that the package's settings keep replaceable (--export-dynamic-symbol=NAME in forge/portage/env), which must then still be
looked up by name, and those in SAME below. Looks through every program and library of ROOT (default: the build root) for the packages that have the setting,
or for those named, and says whether they are linked so there already. In the forge VM, about two minutes."""
import collections, glob, os, re, struct, subprocess, sys

# names that others have too, where it makes no difference whose is used
SAME = {"locale_charset": "gnulib's, in wget and idn2 too: the same instructions in all three, and it keeps nothing",
        "XParseGeometry": "libX11's, and freeglut's copy of it (its check doesn't find X's): the same code in 3.8.0 and libX11 1.8.14, word for word (624), and it keeps nothing"}
# C++'s inline functions: every file that uses one has a copy, all the same (but new and delete are there to be replaced)
INLINE = re.compile(r"_Z(?!n[wa]|d[la])")
FORGE = os.path.dirname(os.path.realpath(__file__)) + "/../../forge/portage/"
root = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.environ.get("G4_WORK", os.path.expanduser("~/work")), "buildroot-ppc"))
settings = {}
for path in glob.glob(FORGE + "package.env/*"):
    for f in (line.split("#")[0].split() for line in open(path)):
        if {"bind-own-functions.conf", "bind-own-names.conf"} & set(f[1:]):
            settings[f[0]] = " ".join(open(FORGE + "env/" + name).read() for name in f[1:])
packages = sys.argv[2:] or list(settings)


def run(*command):
    return subprocess.run(command, capture_output=True, text=True, errors="replace").stdout.splitlines()


def symbols(path):
    """(name, kind, binding, value, defined here) of each name a file deals in."""
    for f in (line.split() for line in run("readelf", "--dyn-syms", "-W", path)):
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


own, owndata, kept, theirs, bad = {}, {}, set(), set(), 0
for package in packages:
    found = glob.glob("%s/var/db/pkg/%s-[0-9]*" % (root, glob.escape(package)))
    if not found:
        sys.exit("%s isn't installed in %s" % (package, root))
    flags = re.sub(r"(?m)^\s*#.*", "", settings.get(package, ""))
    keep = set(re.findall(r"--export-dynamic-symbol=(\w+)", flags))
    alldata = re.search(r"-Bsymbolic(?![-\w])", flags) is not None
    kept |= keep
    for line in open(found[0] + "/CONTENTS"):
        f = line.split()
        if f[0] != "obj" or not re.search(r"\.so(\.|$)", f[1]) or elf(root + f[1]) != 3:
            continue
        here, weak, data = set(), set(), {}
        for name, kind, binding, value, defined in symbols(root + f[1]):
            if defined and kind == "OBJECT":
                data[value] = name
                if alldata:
                    owndata.setdefault(name, set()).add(f[1])
            if defined and kind in ("FUNC", "IFUNC"):
                here.add(name)
                if binding != "WEAK" or not INLINE.match(name):
                    own.setdefault(name, set()).add(f[1])
                if binding == "WEAK" and not INLINE.match(name):
                    weak.add(name)
        theirs.add(f[1])
        r = [x.split() for x in run("readelf", "-rW", root + f[1])]
        named = [x[4].split("@")[0] for x in r if len(x) >= 5 and x[2].startswith("R_PPC")]
        bound = {data[int(x[3], 16)] for x in r if len(x) == 4 and x[2] == "R_PPC_RELATIVE" and int(x[3], 16) in data}
        if bound and not set(named) & set(data.values()) and not alldata:
            print("FAILED: %s is bound to its own data too: %s" % (f[1], ", ".join(sorted(bound)[:5])))
            bad = 1
        named = [n for n in named if n in here]
        loose = [n for n in named if n not in keep]
        print("%s: %s%s" % (f[1], "its own functions are looked up %d times" % len(loose) if loose else "bound to its own functions",
                            "".join(", %s can be replaced" % n for n in sorted(keep & set(named)))))
        for n in sorted(keep & here - set(named)):
            print("FAILED: %s has to stay replaceable in %s" % (n, f[1]))
            bad = 1
        if weak - keep:
            print("FAILED: %s leaves these to be replaced: %s" % (f[1], ", ".join(sorted(weak - keep))))
            bad = 1

# every program and library: what it needs, and what it has of the same name
needs, sonames, again = {}, {}, collections.defaultdict(set)
for folder, _, names in os.walk(root + "/usr"):
    for path in (os.path.join(folder, n) for n in names):
        short = path[len(root):]
        kind = 0 if os.path.islink(path) or short.startswith("/usr/src/") else elf(path)
        if kind not in (2, 3):
            continue
        text = "\n".join(run("readelf", "-dW", path))
        needs[short] = re.findall(r"\(NEEDED\).*\[(.*?)\]", text)
        sonames[(re.findall(r"\(SONAME\).*\[(.*?)\]", text) or [os.path.basename(path)])[0]] = short
        if short not in theirs:
            for name, _, _, value, defined in symbols(path):
                if name in own and (defined or (kind == 2 and value)):
                    again[short].add(name)
                if name in owndata and defined:
                    again[short].add(name)


def process(path):
    """All that's in the process of a program, or that a module brings along."""
    seen, todo = set(), [path]
    while todo:
        p = todo.pop()
        if p not in seen:
            seen.add(p)
            todo += [sonames[n] for n in needs[p] if n in sonames]
    return seen


together = collections.defaultdict(set)
for path in needs:
    inside = process(path)
    for other in inside & set(again):
        for library in inside & theirs:
            together[other, library].add(path)
apart = []
print("%d functions%s of %d libraries, against %d programs and libraries" % (len(own), " and %d variables" % len(owndata) if owndata else "", len(theirs), len(needs) - len(theirs)))
for other, names in sorted(again.items()):
    clash = {n for n in names if any((other, library) in together for library in own.get(n, set()) | owndata.get(n, set()))}
    if clash - kept - set(SAME):
        print("FAILED: %s has these too, in one process with the library: %s" % (other, ", ".join(sorted(clash - kept - set(SAME))[:8])))
        bad = 1
    for n in sorted(clash & kept):
        print("%s puts its own %s in the place of the library's" % (other, n))
    for n in sorted(clash & set(SAME)):
        print("%s has its own %s: %s" % (other, n, SAME[n]))
    if names - clash:
        apart.append("%s (%d)" % (os.path.basename(other), len(names - clash)))
if apart:
    print("some of the same names, but no program needs both them and the library: " + ", ".join(apart))
if not own or len(needs) < 1000:
    sys.exit("FAILED: that isn't a whole system")
print("FAILED" if bad else "== passed")
sys.exit(bad)
