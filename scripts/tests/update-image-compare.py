#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A part of update-image.sh: whether two Macs are the same to the last file.

  update-image-compare.py [--another-run] A B LAYER...

Compared is every path in the LAYERs (what changed on either, as an overlay has it), between A and B: kind, mode, owner, time of last change,
contents, attributes, names (hard links); and the package database, all of it. (--another-run: B was made by another run of Portage than the one the image
was made from, so the times of installing are others. They aren't compared then.) Ends with 0 if there's nothing but what's named here:
"""
import bz2
import collections
import hashlib
import os
import re
import stat
import sys

# Not compared: what's no part of the system, logs, downloads, the package settings (g4-update puts them there, the image doesn't).
OUT = re.compile(r"/(tmp|run|proc|sys|dev|root|var/tmp|var/log|var/db/repos|var/cache/(binhost|g4linux|edb/(dep|binhost|repo-index))|var/lib/g4linux/packages)(/|$)")
# May differ, and why.
MAY = [(re.compile(p), set(what.split()), why) for p, what, why in (
    # The test itself.
    (r"/usr/libexec/g4linux/(g4-update-(image|needs|pick)|g4-after-packages)|/usr/bin/g4(-update)?|/etc/init\.d/g4-update-boot|/etc/fstab|/etc/local\.d/image\.start|/etc/resolv\.conf|/etc/portage/(\._cfg\d+_)?bashrc", "there time has mode", "the test's own"),
    (r"/etc/portage/(binrepos\.conf/.*|g4linux-gnupg/.*|gnupg/.*)|/var/lib/g4linux/update-made", "there time has", "g4-update writes it before either way begins"),
    # Made on each Mac, at the time it's made.
    (r"/etc/(ld\.so\.cache|ld\.so\.conf|profile\.env|csh\.env|environment\.d/10-gentoo-env\.conf|prelink\.conf(\.d/portage\.conf)?)", "time", "made anew by env-update or ldconfig"),
    (r"/var/cache/ldconfig/aux-cache", "time has", "ldconfig's own memory: each library's inode and time"),
    (r".*/(icon-theme\.cache|gschemas\.compiled|mimeinfo\.cache|immodules\.cache|giomodule\.cache|loaders\.cache|base\.css\.ready)", "time", "a list made anew"),
    (r"/usr/share/mime/(?!packages/).*", "time", "the kinds of files, made anew (Portage's own check does that if one is newer than the list, without a package's asking)"),
    (r"/boot/grub(/.*)?|/etc/default/grub", "there time has", "GRUB's menu and its settings: of these Macs only the one that is started has a menu"),
    (r"/var/lib/g4linux/(theme|schemas|applications)\.same", "time has", "says when the files were written"),
    (r"/etc/.*", "time", "g4-setup writes its settings into them again, as they were"),
    (r"/var/lib/g4linux/.*|/Applications(/.*)?", "time", "written by g4-setup, g4-migrate, g4-applications-sync on each Mac"),
    (r"/usr/lib/modules/[^/]+/modules\..*", "time", "depmod's lists"),
    (r"/var/lib/portage/(world|config|world_sets|preserved_libs_registry)", "time", "written by either"),
    (r"/etc/polkit-1/rules\.d", "mode owner", "each start gives it its owner (polkit's tmpfiles.d)"),
    # Portage's own notes.
    (r"/var/db/\.pkg\.portage_lockfile", "there", "the lock of one that was killed: an empty file, as Portage leaves it then, and takes it again"),
    (r"/var/cache/edb/(mtimedb|vdb_blockers\.pickle|vdb_metadata\.pickle|vdb_metadata_delta\.json|counter)", "there time has", "Portage's notes on its last run, and how many packages it has counted"),
)]


ANOTHER = False


def main(a, b, layers):
    paths = set()
    for l in layers:
        for d, ds, fs in os.walk(l):
            ds[:] = [n for n in ds if not OUT.match(f"{d[len(l):]}/{n}/")]
            paths.update(f"{d[len(l):]}/{n}" for n in ds + fs)
    # (Of a folder that only one has: all that's in it.)
    for p in list(paths):
        for x, y in ((a, b), (b, a)):
            if os.path.isdir(x + p) and not os.path.islink(x + p) and not os.path.lexists(y + p):
                paths.update(f"{d[len(x):]}/{n}" for d, ds, fs in os.walk(x + p) for n in ds + fs)
    differ, named, same = collections.defaultdict(list), collections.Counter(), 0
    for p in sorted(p for p in paths if not OUT.match(p + "/") and not p.startswith("/var/db/pkg/")):
        d = difference(what(a + p), what(b + p))
        if not d:
            same += 1
        elif why := next((w for r, may, w in MAY if r.fullmatch(p) and d <= may), None):
            named[why] += 1
        else:
            differ[" ".join(sorted(d))].append(p)

    v = "/var/db/pkg"
    entries = [{f"{c}/{n}" for c in os.listdir(x + v) if os.path.isdir(f"{x}{v}/{c}") for n in os.listdir(f"{x}{v}/{c}")} for x in (a, b)]
    for e in sorted(entries[0] ^ entries[1]):
        differ["a package that only one has"].append(e)
    for e in sorted(entries[0] & entries[1]):
        x, y = f"{a}{v}/{e}", f"{b}{v}/{e}"
        if d := difference(what(x), what(y)):
            differ["database: " + " ".join(sorted(d))].append(e)
        for f in sorted({*os.listdir(x), *os.listdir(y)}):
            d = difference(what(f"{x}/{f}"), what(f"{y}/{f}"))
            if f in ("COUNTER", "metadata") and d <= {"has", "time"} and written(f"{x}/{f}") == written(f"{y}/{f}"):
                named["which package was put in when (COUNTER, and metadata, which has it too)"] += bool(d)
            elif d:
                differ["database: " + " ".join(sorted(d))].append(f"{e}/{f}" + (lines(what(f"{x}/{f}")["has"], what(f"{y}/{f}")["has"]) if "has" in d else ""))
    print(f"the same: {same} paths, {len(entries[0] & entries[1])} packages' entries. As named: " + "; ".join(f"{n} {w}" for w, n in named.items() if n))
    for d, ps in sorted(differ.items()):
        print(f"DIFFERENT ({d}): {len(ps)}", *ps[:12], sep="\n   ")
    return 1 if differ else 0


def written(p):
    """What a COUNTER or metadata file says but for the count and the time, and whether Portage would go by it (its folder's last change)."""
    if p.endswith("/COUNTER"):
        with open(p) as f:
            return f.read().strip().isdigit()
    with open(p, errors="surrogateescape") as f:
        lines = f.read().splitlines()
    return [l for l in lines if not l.startswith(("COUNTER=", "#dir_mtime="))], f"#dir_mtime={os.stat(os.path.dirname(p)).st_mtime_ns}" in lines


def what(p):
    try:
        s = os.lstat(p)
    except (FileNotFoundError, NotADirectoryError):
        return None
    k = stat.S_IFMT(s.st_mode)
    has = ""
    if k == stat.S_IFLNK:
        has = os.readlink(p)
    elif k == stat.S_IFREG:
        with open(p, "rb") as f:
            if ANOTHER and p.endswith("/CONTENTS"):
                has = [l.rsplit(b" ", 1)[0] if l[:4] in (b"obj ", b"sym ") else l for l in f]
            elif p.endswith("/var/lib/portage/config") or ANOTHER and p.endswith("/var/lib/portage/world"):
                has = sorted(l for l in f if not l.startswith(b"/etc/portage/bashrc "))    # (The order says nothing. The bashrc may be the test's own.)
            elif ANOTHER and p.endswith("/environment.bz2"):
                has = re.sub(rb"(?ms)^(g4_\w+|post_pkg_\w+) \(\) *\n\{.*?^\}\n", b"", bz2.decompress(f.read()))    # (Portage keeps the bashrc's functions with each package.)
            else:
                has = hashlib.file_digest(f, "md5").hexdigest()
    folder = k == stat.S_IFDIR
    return {"kind": k, "mode": stat.S_IMODE(s.st_mode), "owner": (s.st_uid, s.st_gid), "time": folder or ANOTHER or s.st_mtime_ns, "has": has, "names": folder or s.st_nlink,
            "attributes": {n: os.getxattr(p, n, follow_symlinks=False) for n in os.listxattr(p, follow_symlinks=False) if "overlay" not in n}}


def lines(x, y):
    """What differs in an entry's file, if it's lines that were compared."""
    x, y = ([l.rstrip(b"\n") for l in (v.splitlines() if isinstance(v, bytes) else v)] if isinstance(v, (bytes, list)) else [] for v in (x, y))
    if x and sorted(x) == sorted(y):
        return " (the same lines in another order)"
    return "".join(f"\n      only {who}: {l[:200].decode(errors='replace')}" for who, one, other in (("A", x, y), ("B", y, x)) for l in [l for l in one if l not in set(other)][:6])


def difference(x, y):
    if x is None or y is None:
        return {"there"} if x is not y else set()
    return {k for k in x if x[k] != y[k]}


if __name__ == "__main__":
    args = sys.argv[1:]
    if args[0] == "--another-run":
        ANOTHER = args.pop(0)
    sys.exit(main(args[0], args[1], args[2:]))
