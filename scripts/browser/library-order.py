#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""library-order.py ROOT [--check]: the libraries that a large program looks into first when it starts.

When a program starts, each name it uses is looked for in its libraries, one after another, in the order in which they are linked.
The Browser has a hundred libraries and 35,000 names. So those with the most names are linked first: browser/first-libraries,
apps/mail/first-libraries, and overlay/net-libs/webkit-gtk/files/first-libraries for the engine's own processes. This writes these
lists, from what the programs in ROOT (a build root) really look for. Run it again when a list's library is gone or has a new name:
the packages don't build then. With --check, nothing is written: it says whether the lists fit ROOT, and whether its programs are
linked that way. In the forge VM, about a minute."""
import collections, glob, os, re, subprocess, sys

LISTS = {"browser/first-libraries": "/usr/bin/g4-browser", "apps/mail/first-libraries": "/usr/bin/g4-mail",
         "overlay/net-libs/webkit-gtk/files/first-libraries": "/usr/libexec/webkit2gtk-4.1/WebKitWebProcess"}
MOST = 20
FEWEST = 60  # names: less isn't worth a place
# Not these: their file names change with their versions, and a program that is linked with the old one wouldn't start.
MOVING = re.compile(r"lib(icu.*|xml2|xslt|avif|dav1d|unistring|webp.*|jpeg|crypto|ssl|gnutls|nettle|hogweed|enchant.*|jxl.*|hyphen|seccomp|gcrypt|tasn1)\.so")
# The same function in both of them, from the same source (libm's are libc's own), or one of C++'s inline ones, of which every library has a copy.
SAME = {("libm.so.6", "libc.so.6"), ("libc.so.6", "libm.so.6")}
INLINE = re.compile(r"_Z(?!n[wa]|d[la])")

here = os.path.dirname(os.path.realpath(__file__)) + "/../../"
arguments = [a for a in sys.argv[1:] if not a.startswith("--")]
if len(arguments) != 1:
    sys.exit(__doc__)
root, check = os.path.abspath(arguments[0]), "--check" in sys.argv
wrong = []


def run(program, *settings):
    """What ld.so says when the program starts: (who looks, name, version) → where it's found, and the libraries' order."""
    command = [] if os.geteuid() == 0 else ["sudo"]
    command += ["chroot", root, "/usr/bin/env", "-i", "PATH=/usr/bin", "LANG=C.UTF-8", "QEMU_CPU=7447a", *settings, "timeout", "100", program, "--help"]
    found = {}
    text = subprocess.run(command, capture_output=True, text=True, errors="replace")
    for line in (text.stdout + text.stderr).splitlines():
        m = re.search(r"binding file (\S+) \[\d+\] to (\S+) \[\d+\]: \w+ symbol .(\S+?)'(?: \[(\S+)\])?", line)
        if m and os.path.basename(m[1]) != "env" and os.path.basename(m[1]) != "timeout":
            found.setdefault((os.path.basename(m[1]), m[3], m[4]), os.path.basename(m[2]))
    return found


def file_of(so):
    return next((f for d in ("lib", "usr/lib", "usr/lib/gcc/*/*") for f in glob.glob(f"{root}/{d}/{so}")), None)


def listed(path):
    return [line.split("#")[0].strip() for line in open(here + path) if line.split("#")[0].strip()]


def needed(path):
    return re.findall(r"\(NEEDED\).*\[(.*?)\]", subprocess.run(["readelf", "-dW", path], capture_output=True, text=True).stdout)


for path, program in LISTS.items():
    if not os.path.exists(root + program):
        wrong.append(f"{program} isn't in {root}")
        continue
    before = run(program, "LD_DEBUG=bindings")
    names = collections.Counter(before.values())
    others = {so for lib in {who for who, _, _ in before} | set(names) if file_of(lib) for so in needed(file_of(lib))}
    others |= {where for (who, _, _), where in before.items() if who == os.path.basename(program)}
    first = [so for so, n in names.most_common() if n >= FEWEST and ".so." in so and not so.startswith("ld") and not MOVING.match(so)][:MOST]
    if check:
        first = listed(path)
        for so in first:
            if not file_of(so):
                wrong.append(f"{path}: {so} isn't in {root}")
            elif so not in others:
                wrong.append(f"{path}: {so} is only loaded because it's on the list")
        linked = needed(root + program)[:len(first)]
        print(f"{program}: {len(before)} names, {sum(names[so] for so in first)} of them in the {len(first)} libraries of the list; "
              + ("linked in this order" if linked == first else "NOT linked in this order"))
        if linked != first:
            wrong.append(f"{program} isn't linked in the order of {path}")
        continue
    after = run(program, "LD_DEBUG=bindings", "LD_PRELOAD=" + ":".join(first))
    if before.keys() != after.keys() or not before:
        wrong.append(f"{program}: other names are looked for with this order ({len(before)} and {len(after)})")
    for key in before.keys() & after.keys():
        if before[key] != after[key] and (before[key], after[key]) not in SAME and not INLINE.match(key[1]):
            wrong.append(f"{program}: {key[1]} for {key[0]} would come from {after[key]} instead of {before[key]}")
    with open(here + path, "w") as f:
        f.write("# The libraries that " + os.path.basename(program) + " looks into first, those with the most names (scripts/browser/library-order.py makes this).\n")
        f.writelines(so + "\n" for so in first)
    print(f"{path}: {len(first)} of {len(names)} libraries have {sum(names[so] for so in first)} of {len(before)} names")

for w in wrong:
    print("WRONG:", w)
print("== failed" if wrong else "== passed")
sys.exit(bool(wrong))
