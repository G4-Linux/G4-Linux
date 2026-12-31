#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""update-image.py: an update as one image, for Macs that are in one known state.

  update-image.py BEFORE AFTER OUT --release 2027 --revision 22 --from 21 --flavour up [--packages DIR]...

BEFORE and AFTER are two installed systems (their root folders): a Mac with the last update, and the
same Mac once Portage has installed the new one. What Portage did between the two is written down once,
here, so that a Mac needn't work it out again (installer/g4-update-image puts it in place):

  OUT/image-2027-u22-from-u21-up.list       (JSON, packed with zstd) what the update changes: for each file its path,
                kind, mode, owner, what it may be before (MD5, as in Portage's own lists) and what it is
                after; the folders they're in; what goes; the packages; whose numbers and which links it goes
                by; which of the system's lists are made again at the end
  OUT/image-2027-u22-from-u21-up.data       the new files' contents one after another, packed with zstd,
                then the package database's new entries. The list has its size and SHA-256.

The list is what gets signed (forge/release.sh's sign, as for the package settings).

Whatever it can't be sure of stops it, with the reason, and then there's no image: the update still
goes out as packages. So it is for a package with a step of its own that isn't known here (see STEPS), one
that the finishing of a half-done update itself needs (CORE), and libraries that Portage kept for
programs that still use the old ones.

A file whose contents AFTER has changed since (g4-setup writes into some in /etc) is taken from its
package instead: --packages, the folders with the releases' packages (out/release/2027-u22/packages).
"""
import argparse
import base64
import bz2
import functools
import glob
import hashlib
import importlib.machinery
import importlib.util
import io
import json
import os
import re
import stat
import subprocess
import sys
import tarfile

FORMAT = 1
KERNELS = ("sys-kernel/g4linux-kernel", "sys-kernel/g4linux-kernel-smp")
LEFT_OUT = ("g4linux/personal", "sys-firmware/b43-firmware")
# What it takes to start a Mac as far as finishing a half-done update, and to finish it. While one of these is being
# replaced, nobody could.
CORE = {"dev-lang/python", "dev-lang/python-exec", "sys-libs/glibc", "app-shells/bash", "sys-apps/coreutils", "sys-apps/openrc",
        "sys-apps/util-linux", "sys-apps/sysvinit", "sys-apps/baselayout", "sys-apps/portage"}
# Written by tools on each Mac, whichever package lists them.
MADE = re.compile(r"^/usr/lib/gtk-[0-9.]+/[0-9.]+/immodules\.cache$|^/usr/lib/gdk-pixbuf-2\.0/[0-9.]+/loaders\.cache$"
                  r"|^/usr/lib/gio/modules/giomodule\.cache$|^/usr/share/glib-2\.0/schemas/gschemas\.compiled$|/icon-theme\.cache$"
                  r"|^/usr/share/applications/mimeinfo\.cache$|^/usr/share/mime/(?!packages/)|^/etc/ld\.so\.cache$|^/usr/share/fonts/.*/fonts\.(dir|scale)$|^/usr/share/info/dir$")

# ---- What packages do beside bringing files ----
# A package's own steps (pkg_preinst, pkg_postinst, pkg_prerm, pkg_postrm) come from its database entry. These functions of
# Gentoo's are known: they make one of the system's lists again from what's installed, or only prepare that or say something. The lists are made once
# at the end instead, by the paths that changed (hooks_for, below), as Portage's steps make them from the folders too.
KNOWN = set("""
xdg_pkg_preinst xdg_pkg_postinst xdg_pkg_postrm xdg_desktop_database_update xdg_icon_cache_update xdg_mimeinfo_database_update
gnome2_pkg_preinst gnome2_pkg_postinst gnome2_pkg_postrm gnome2_schemas_savelist gnome2_schemas_update gnome2_gdk_pixbuf_savelist
gnome2_gdk_pixbuf_update gnome2_giomodule_cache_update gnome2_query_immodules_gtk3 gnome2_gconf_savelist gnome2_scrollkeeper_savelist
gnome2_scrollkeeper_update xorg-3_pkg_postinst xorg-3_pkg_postrm optfeature optfeature_header
fcaps_pkg_postinst
elog einfo ewarn einfon ebegin eend debug-print debug-print-function
""".split())                    # (fcaps: what it gives a program is on the file itself, in AFTER, and comes along: its mode, its attributes)
# Those that aren't a plain list of such calls, by the start of the SHA-256 of what they are (as it's printed for one that isn't here), read by
# somebody, with what stands for them at the end.
STEPS = {
    "545caddfa73d5a93": ("depmod", "grub"),     # the kernels', after installing: the modules' list, the disk's name in GRUB's settings, GRUB's menu
    "a3cd7738d9c3334e": ("depmod", "grub"),     # ... which fails if the menu can't be made (g4-update-image keeps the older kernels then)
    "f69a5f5707a22fbc": (),                     # dm: only says how to use it
    "bec8e7325746e30b": (),                     # gtk+ 3, before installing: takes along the Mac's list of input methods, which is made again anyway
    "ce4ee73d2beafe75": (),                     # ... after it: that list (hooks_for sees it by the path), and words about Evince
    "fcf737e88d427898": (),                     # ... after removing: that list goes only if no GTK 3 is left
    "35c97dabf9e01d66": ("tmpfiles",),          # branding, after installing: the settings' descriptions, the files that g4linux.conf names, words
    "9c9d81595721d80f": (),                     # pbbuttonsd: only says how to use it
    "315e1d83cd4f5a85": (),                     # mpv, after installing: lists that hooks_for sees by the path, and words about yt-dlp
    "36ccca0a6f2d28c7": ("help",),              # help, after installing: its service starts with the Mac, and words
    "18fee235cb56a713": (),                     # ... before removing: nothing if another version takes its place (else see UPDATED_ONLY)
}
UPDATED_ONLY = {"18fee235cb56a713"}             # these do more for a package that goes for good: it isn't known here then
PHASES = ("pkg_preinst", "pkg_postinst", "pkg_prerm", "pkg_postrm")
# What forge/image.sh leaves out of the discs, though the packages have it. A Mac gets it with a package's next update, so which of it is there depends on
# the disc a Mac began with: of these the image has what's new and what stayed the same, for a Mac that hasn't got it.
NOT_ON_DISCS = re.compile(r"^/usr/share/(doc|info|gtk-doc|mythes|icons/macOS-White|fonts/urw-fonts|cups)/|^/usr/share/locale/(?!en[/_])|^/usr/lib/(?!gcc/).*\.l?a$"
                          r"|^/usr/libexec/cups/command/|^/usr/bin/(ippeveprinter|ppdc|ppdhtml|ppdi|ppdmerge|ppdpo|fix-qdf|zlib-flate|qpdf)$")


def stop(*why):
    print("no image:", *why, file=sys.stderr)
    sys.exit(3)


def read(path, mode="r"):
    try:
        with open(path, mode, **({} if "b" in mode else {"errors": "surrogateescape"})) as f:
            return f.read()
    except FileNotFoundError:
        return b"" if "b" in mode else ""


VERSION = re.compile(r"^(.+?)-(\d[^-/]*(?:-r\d+)?)$")


class Package:
    def __init__(self, root, cpv):
        self.root, self.cpv, self.dir = root, cpv, f"{root}/var/db/pkg/{cpv}"
        self.cp = VERSION.match(cpv)[1]
        self.built = read(self.dir + "/BUILD_TIME").strip()
        self.slot = read(self.dir + "/SLOT").strip()
        self.name = f"{self.cp}:{self.slot.split('/')[0]}"
        self.counter = int(read(self.dir + "/COUNTER").strip() or 0)

    @functools.cached_property
    def contents(self):
        """{path: (kind, MD5 or target or None, time or None)}"""
        out = {}
        for l in read(self.dir + "/CONTENTS").splitlines():
            kind, rest = l.split(" ", 1)
            if kind == "obj":
                p, md5, t = rest.rsplit(" ", 2)
                out[p] = ("obj", md5, int(t))
            elif kind == "sym":
                p, to = rest.split(" -> ", 1)
                to, t = to.rsplit(" ", 1)
                out[p] = ("sym", to, int(t))
            else:
                out[rest] = (kind, None, None)
        return out

    def steps(self):
        """The bodies of its steps: {phase: text}, and every function of its environment."""
        raw = read(self.dir + "/environment.bz2", "rb")
        env = bz2.decompress(raw).decode(errors="replace") if raw else ""
        functions = {m[1]: m[2] for m in re.finditer(r"^([A-Za-z0-9_.+-]+) \(\) *\n\{ *\n(.*?)^\}", env, re.S | re.M)}
        return {p: functions[p] for p in PHASES if p in functions}


def database(root):
    out = {}
    vdb = f"{root}/var/db/pkg"
    for cat in sorted(os.listdir(vdb)):
        for pf in sorted(os.listdir(f"{vdb}/{cat}")) if os.path.isdir(f"{vdb}/{cat}") else ():
            if not pf.startswith("-") and VERSION.match(f"{cat}/{pf}") and os.path.isdir(f"{vdb}/{cat}/{pf}"):
                p = Package(root, f"{cat}/{pf}")
                if p.cp not in LEFT_OUT:
                    out[p.cpv] = p
    return out


def known_steps(p, phases, unknown, goes=False):
    """What stands at the end for a package's own steps in these phases."""
    hooks, steps = set(), p.steps()
    has = read(p.dir + "/DEFINED_PHASES").split()
    for phase in phases:
        body = steps.get(phase)
        if body is None:
            # (What it says it has must be there to be read. "-": it has none.)
            if not has or phase.removeprefix("pkg_") in has:
                unknown.append((p.cpv, phase, "(it can't be read)"))
        elif digest(body) in STEPS and not (goes and digest(body) in UPDATED_ONLY):
            hooks.update(STEPS[digest(body)])
        elif not all(c in KNOWN for c in calls(body)):
            unknown.append((p.cpv, phase, body))
    return hooks


QUOTED = re.compile(r"""\\.|'[^']*'|"(?:[^"\\`$]|\\.|\$(?!\())*\"""", re.S)
CALL = re.compile(r"""\s*([\w.+-]+)(?:\s+[^\s;&|<>()`"']+)*\s*;?\s*""")


def calls(body):
    """What a step calls, if it's nothing but one plain call on each line. For anything else on a line (a second command behind the first, whatever
    joins them, one whose words are used, something written to a file) there's a None in it."""
    return [(m := CALL.fullmatch(l)) and m[1] for l in QUOTED.sub("Q", body).splitlines() if l.strip()]


def digest(body):
    return hashlib.sha256("\n".join(l.strip() for l in body.strip().splitlines()).encode()).hexdigest()[:16]


class Packages:
    """Files as a package brings them, from the releases' folders."""

    def __init__(self, dirs):
        self.dirs, self.open = dirs, {}

    def get(self, p, path):
        if p.cpv not in self.open:
            cat, pf = p.cpv.split("/")
            for d in self.dirs:
                for f in glob.glob(f"{glob.escape(d)}/{glob.escape(cat + '--')}*--{glob.escape(pf.replace('+', '_'))}-[0-9]*.gpkg.tar"):
                    files, built = self.unpack(f)
                    if built == p.built:
                        self.open[p.cpv] = files
        files = self.open.get(p.cpv) or stop(f"{path} isn't as {p.cpv} brought it, and its package isn't in", *self.dirs)
        return files(path)

    @staticmethod
    def unpack(f):
        parts = {}
        with tarfile.open(f) as t:
            for m in t:
                n = os.path.basename(m.name)
                if n.startswith(("image.tar", "metadata.tar")) and not n.endswith(".sig"):
                    data = t.extractfile(m).read()
                    if n.endswith(".zst"):
                        data = subprocess.run(["zstd", "-dc"], input=data, stdout=subprocess.PIPE, check=True).stdout
                    parts[n.split(".")[0]] = tarfile.open(fileobj=io.BytesIO(data))
        meta, image = parts["metadata"], parts["image"]
        built = meta.extractfile(next(m for m in meta if m.name.endswith("/BUILD_TIME"))).read().decode().strip()

        def file(path):
            m = image.getmember("image" + path)
            return m, image.extractfile(m).read()
        return file, built


def real(root, path):
    """A path's folder with links followed inside ROOT: /lib/x and /usr/lib/x are the same file."""
    d, n = os.path.split(path)
    return os.path.join(real_dir(root, d), n)


@functools.lru_cache(maxsize=None)
def real_dir(root, d):
    if d in ("", "/"):
        return "/"
    p = os.path.join(real_dir(root, os.path.dirname(d)), os.path.basename(d))
    for _ in range(20):
        if not os.path.islink(root + p):
            return p
        to = os.readlink(root + p)
        p = os.path.normpath(to if to.startswith("/") else os.path.join(os.path.dirname(p), to))
        p = os.path.join(real_dir(root, os.path.dirname(p)), os.path.basename(p)) if p != "/" else p
    return p


def tool():
    """installer/g4-update-image: both look at a Mac's settings for Portage the same way."""
    at = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "installer", "g4-update-image")
    spec = importlib.util.spec_from_loader("g4_update_image", importlib.machinery.SourceFileLoader("g4_update_image", at))
    m = importlib.util.module_from_spec(spec)
    sys.dont_write_bytecode = True
    spec.loader.exec_module(m)
    return m


def people(root, what):
    """/etc/passwd or /etc/group: {name: number}"""
    out = {}
    for l in read(f"{root}/etc/{what}").splitlines():
        if len(w := l.split(":")) > 2:
            out.setdefault(w[0], int(w[2]))
    return out


def md5(path):
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "md5").hexdigest()


def extra(path):
    """A file's extended attributes (what a program may do without being root)."""
    return {n: base64.b64encode(os.getxattr(path, n, follow_symlinks=False)).decode()
            for n in os.listxattr(path, follow_symlinks=False) if not n.startswith(("trusted.overlay.", "user.overlay."))}


def hooks_for(paths, others):
    """Which of the system's lists have to be made again, by what changed, and OTHERS after them."""
    want = []
    starts = lambda *d: any(p.startswith(d) for p in paths)
    if starts("/etc/env.d/"):
        want.append("env")
    if any(re.search(r"\.so(\.|$)", p) for p in paths):
        want.append("libraries")
    for name, d in (("schemas", "/usr/share/glib-2.0/schemas/"), ("giomodules", "/usr/lib/gio/modules/"), ("pixbuf", "/usr/lib/gdk-pixbuf-2.0/"),
                    ("immodules3", "/usr/lib/gtk-3.0/3.0.0/"), ("mime", "/usr/share/mime/"), ("desktop", "/usr/share/applications/"), ("icons", "/usr/share/icons/")):
        if starts(d) or name == "immodules3" and starts("/usr/lib/libgtk-3.so"):
            want.append(name)
    return want + others


def main():
    a = argparse.ArgumentParser()
    a.add_argument("before"), a.add_argument("after"), a.add_argument("out")
    a.add_argument("--release", required=True), a.add_argument("--revision", type=int, required=True)
    a.add_argument("--from", dest="was", type=int, required=True), a.add_argument("--flavour", choices=("up", "smp"), required=True)
    a.add_argument("--packages", action="append", default=[]), a.add_argument("--level", default="19")
    a.add_argument("--again", metavar="NAME", nargs="+", help="for measuring: these installed packages over themselves (BEFORE and AFTER are the same)")
    a = a.parse_args()
    B, A = a.before.rstrip("/"), a.after.rstrip("/")
    for root, rev in ((B, a.was), (A, a.revision)):
        has = read(f"{root}/etc/g4linux/revision").strip()
        if has != str(rev):
            stop(f"{root} has update {has or 'none'}, not {rev}")
        kept = read(f"{root}/var/lib/portage/preserved_libs_registry").strip()
        if kept not in ("", "{}"):
            stop(f"{root} has libraries that Portage kept for programs that still use them")
    before, after = database(B), database(A)
    packages = Packages(a.packages)

    # ---- The packages ----
    changed = sorted((p for c, p in after.items() if (p.cp in a.again if a.again else c not in before or before[c].built != p.built)), key=lambda p: p.counter)
    if not changed:
        stop("no package has changed")
    if a.again and (A != B or any(p.cp in KERNELS for p in changed)):
        stop("--again is for one system, and not for kernels")
    ours = KERNELS[a.flavour == "smp"]
    by_name = {}
    for p in before.values():
        by_name.setdefault(p.name, []).append(p)
    moves, kernel, unknown, hooks = [], None, [], set()
    for p in changed:
        old = by_name.get(p.name, [])
        if len(old) > 1:
            stop(f"{p.name} was there more than once: {', '.join(o.cpv for o in old)}")
        if p.cp in KERNELS:
            if p.cp != ours or kernel or old:
                stop(f"kernels: {p.cpv}, for a Mac with {ours}")
            names = [m[1] for f in p.contents if (m := re.match(r"^/boot/vmlinux-(.+)$", f))]
            if len(names) != 1:
                stop(f"{p.cpv} has {len(names)} kernels in /boot")
            kernel = {"package": p.cpv, "slot": p.slot.split("/")[0], "name": names[0]}
        if p.cp in CORE:
            stop(f"{p.cpv}: finishing an update that was cut off needs it itself")
        moves.append((old[0] if old else None, p))
        hooks |= known_steps(p, ("pkg_preinst", "pkg_postinst"), unknown)
    names_after = {p.name for p in after.values()}
    gone = [p for p in before.values() if p.name not in names_after and p.cp not in KERNELS]
    for p in gone:
        if p.cp in CORE:
            stop(f"{p.cpv} would go: finishing an update that was cut off needs it itself")
    for p in [o for o, _ in moves if o] + gone:
        known_steps(p, ("pkg_prerm", "pkg_postrm"), unknown, p in gone)
    if unknown:
        for cpv, phase, body in unknown:
            print(f"---- {cpv}: {phase} ({digest(body)})\n{body.rstrip()}", file=sys.stderr)
        stop(f"{len(unknown)} steps of packages aren't known here: read them, and add what stands for them to STEPS")

    # ---- Their files ----
    owned = {}                                      # after: whose each path is (its folder's links followed)
    for p in after.values():
        for path in p.contents:
            owned[real(A, path)] = p.cpv
    files, dirs, seen, wrong, data = [], {}, {}, [], []
    inodes, links, ways = {}, {}, {"/"}
    users, groups = people(A, "passwd"), people(A, "group")

    def folder(r, whose):
        """It's there after the update, and so are those it's in: a Mac may lack any of them (NOT_ON_DISCS)."""
        while r != "/" and r not in dirs:
            if not os.path.isdir(A + r):
                if not a.again:
                    wrong.append(f"{r}, a folder of {whose}, isn't there")
                return
            s = os.stat(A + r)
            dirs[r] = [r, stat.S_IMODE(s.st_mode), s.st_uid, s.st_gid]
            r = os.path.dirname(r)

    for old, p in moves:
        was = {real(B, k): v for k, v in old.contents.items()} if old else {}
        for path, (kind, what, when) in p.contents.items():
            d = path if kind == "dir" else os.path.dirname(path)
            folder(real_dir(A, d), p.cpv)
            while d not in ways:
                ways.add(d)
                if os.path.islink(A + (at := real(A, d))):
                    links[at] = real_dir(A, d)      # (must be so on every Mac)
                    if real_dir(B, d) != links[at]:
                        wrong.append(f"{d} leads to another folder than it did")
                d = os.path.dirname(d)
            if kind == "dir":
                continue
            r = real(A, path)
            if r in seen:
                wrong.append(f"{path} is in {seen[r]} and {p.cpv}")
                continue
            seen[r] = p.cpv
            if MADE.search(r):
                continue
            prior = was.get(r)
            if kind == "sym":
                if not os.path.islink(A + r) or os.readlink(A + r) != what:
                    if a.again:
                        continue                    # (as below)
                    wrong.append(f"{path} isn't the link that {p.cpv} brought")
                    continue
                s = os.lstat(A + r)
                may = {prior[1]} if prior and prior[0] == "sym" else set()
                if os.path.islink(B + r):
                    may.add(os.readlink(B + r))
                elif os.path.lexists(B + r):
                    wrong.append(f"{path} was no link")
                files.append({"path": r, "kind": "l", "to": what, "uid": s.st_uid, "gid": s.st_gid, "time": s.st_mtime_ns, "was": sorted(may), "had": bool(prior), "there": os.path.lexists(B + r)})
                continue
            if kind != "obj":
                wrong.append(f"{path} is a {kind}")
                continue
            body = None
            if not os.path.isfile(A + r) or os.path.islink(A + r) or md5(A + r) != what:
                if a.again:
                    continue                        # (changed on this Mac since: it stays as it is)
                m, body = packages.get(p, path)
                if hashlib.md5(body).hexdigest() != what:
                    wrong.append(f"{path} isn't what {p.cpv}'s own list says")
                    continue
                # (Whose it is goes by the name, as with Portage.)
                e = {"mode": m.mode, "uid": users.get(m.uname, m.uid), "gid": groups.get(m.gname, m.gid), "time": when * 10**9, "size": len(body)}
                x = {}
            else:
                s = os.lstat(A + r)
                e = {"mode": stat.S_IMODE(s.st_mode), "uid": s.st_uid, "gid": s.st_gid, "time": s.st_mtime_ns, "size": s.st_size}
                if s.st_mtime_ns // 10**9 != when:
                    e["time"] = when * 10**9
                x = extra(A + r)
                if s.st_nlink > 1:
                    first = inodes.setdefault((s.st_dev, s.st_ino), r)
                    if first != r:
                        e["same"] = first           # (one file with two names)
            if x:
                e["x"] = x
            may = {prior[1]} if prior and prior[0] == "obj" else set()
            keep = False
            if os.path.isfile(B + r) and not os.path.islink(B + r):
                s, m = os.lstat(B + r), md5(B + r)
                may.add(m)
                # (Portage leaves a file that's the same alone, but for its time. One in /etc may have been changed by the Mac's owner,
                # who is offered the new one then: so it's always here.)
                keep = not a.again and m == what and not r.startswith("/etc/") and (stat.S_IMODE(s.st_mode), s.st_uid, s.st_gid) == (e["mode"], e["uid"], e["gid"]) and extra(B + r) == x and s.st_nlink == 1 and "same" not in e
            elif os.path.lexists(B + r):
                wrong.append(f"{path} was no file")
            e = {"path": r, "kind": "f", "md5": what, "old": prior[1] if prior and prior[0] == "obj" else None, "was": sorted(may), "had": bool(prior), "there": os.path.lexists(B + r)} | e
            if keep:
                e["keep"] = True
            if "same" not in e and (not keep or NOT_ON_DISCS.match(r)):
                e["n"] = len(data)
                data.append(body if body is not None else A + r)
            files.append(e)
    for f in files:
        if "same" in f:
            next(o for o in files if o["path"] == f["same"])["linked"] = True
    for _, p in moves:
        if any(not f.startswith("/") for f in p.contents):
            wrong.append(f"{p.cpv} has odd paths")

    # ---- What goes ----
    going, folders = [], set()
    for p in [o for o, _ in moves if o] + gone:
        for path, (kind, what, when) in p.contents.items():
            r = real(B, path)
            if r in owned or (r.startswith("/usr/lib/modules/") or r.startswith("/lib/modules/")):      # (as UNINSTALL_IGNORE has it)
                continue
            if kind == "dir":
                folders.add(r)
            elif kind in ("obj", "sym") and not MADE.search(r):
                here = os.readlink(B + r) if os.path.islink(B + r) else md5(B + r) if os.path.isfile(B + r) else None
                going.append({"path": r, "kind": "f" if kind == "obj" else "l", "was": [what] + [here] * (here not in (None, what)), "time": when})
            elif kind not in ("obj", "sym"):
                wrong.append(f"{path} is a {kind}")
    # Whose they are, by name: these must have the same numbers on every Mac.
    owners = [(f["uid"], f["gid"]) for f in files] + [(u, g) for _, _, u, g in dirs.values()] + [(s.st_uid, s.st_gid) for _, p in moves for f in ("", *os.listdir(p.dir)) for s in [os.lstat(f"{p.dir}/{f}")]]
    ids = []
    for what, known, numbers in (("user", users, {u for u, _ in owners}), ("group", groups, {g for _, g in owners})):
        by_number = {n: name for name, n in reversed(known.items())}
        wrong += [f"{what} {n} has no name" for n in sorted(numbers) if n not in by_number]
        ids.append({by_number[n]: n for n in sorted(numbers) if n in by_number})
    if wrong:
        print(*wrong[:40], sep="\n", file=sys.stderr)
        stop(f"{len(wrong)} files can't be described")
    # For a Mac with more packages than this one: libraries, by the names programs ask for, and packages that aren't there any more after it.
    provided = lambda ps: {n for p in ps for l in read(p.dir + "/NEEDED.ELF.2").splitlines() if (n := l.split(";")[2])}
    libraries = provided([o for o, _ in moves if o] + gone) - provided(after.values())
    needed = sorted({p.cp for p in gone} | {n.cp for o, n in moves if o and o.slot != n.slot})

    # ---- The package database's entries ----
    entries = []
    for _, p in moves:
        e = {"package": p.cpv, "built": p.built, "files": []}
        s = os.stat(p.dir)
        e["mode"], e["uid"], e["gid"] = stat.S_IMODE(s.st_mode), s.st_uid, s.st_gid
        for n in sorted(os.listdir(p.dir)):
            f = f"{p.dir}/{n}"
            s = os.lstat(f)
            if not stat.S_ISREG(s.st_mode):
                stop(f"{f} is no file")
            if n == "COUNTER":                      # (each Mac counts for itself)
                body = b""
            else:
                body = read(f, "rb")
            e["files"].append({"name": n, "size": len(body), "mode": stat.S_IMODE(s.st_mode), "uid": s.st_uid, "gid": s.st_gid, "time": s.st_mtime_ns})
            data.append(body)
        entries.append(e)

    # ---- Written ----
    paths = [f["path"] for f in files] + [g["path"] for g in going]
    want = hooks_for(paths, [h for h in ("tmpfiles", "help", "depmod", "grub") if h in hooks])
    name = f"image-{a.release}-u{a.revision}-from-u{a.was}-{a.flavour}"
    os.makedirs(a.out, exist_ok=True)
    packed = f"{a.out}/{name}.data"
    size = 0
    with open(packed, "wb") as out:
        z = subprocess.Popen(["zstd", "-q", f"-{a.level}", "-T1", "-c"], stdin=subprocess.PIPE, stdout=out)
        for d in data:
            if isinstance(d, bytes):
                z.stdin.write(d)
                size += len(d)
            else:
                with open(d, "rb") as f:
                    while c := f.read(1 << 20):
                        z.stdin.write(c)
                        size += len(c)
        z.stdin.close()
        if z.wait():
            stop("zstd failed")
    with open(packed, "rb") as f:
        sha = hashlib.file_digest(f, "sha256").hexdigest()
    if size != sum(f["size"] for f in files if "n" in f) + sum(f["size"] for e in entries for f in e["files"]):
        stop("the files changed while they were read")
    paths_of = lambda p: hashlib.sha256("\n".join(sorted(f"{v[0]} {k}" for k, v in p.contents.items())).encode(errors="surrogateescape")).hexdigest()
    d = {
        "format": FORMAT, "release": a.release, "revision": a.revision, "from": a.was, "flavour": a.flavour,
        "data": {"name": f"{name}.data", "size": os.path.getsize(packed), "sha256": sha, "unpacked": size},
        "packages": [{"old": o.cpv if o else None, "old_built": o.built if o else None, "old_paths": paths_of(o) if o else None, "new": n.cpv} for o, n in moves],
        "gone": [{"old": p.cpv, "old_built": p.built, "old_paths": paths_of(p)} for p in gone],
        "again": bool(a.again), "kernel": kernel, "names": sorted({p.name for p in before.values() if p.cp not in KERNELS}), "choices": tool().choices(B),
        "libraries_go": sorted(libraries), "needed": needed,
        "users": ids[0], "groups": ids[1], "links": links, "dirs": sorted(dirs.values()), "files": files, "going": going, "folders": sorted(folders, reverse=True), "entries": entries, "hooks": want,
    }
    text = json.dumps(d, separators=(",", ":"), ensure_ascii=True).encode()
    with open(f"{a.out}/{name}.list", "wb") as out:
        subprocess.run(["zstd", "-q", "-19", "-c"], input=text, stdout=out, check=True)
    n = sum("n" in f for f in files)
    print(f"{name}: {len(moves)} packages, {len(files)} files ({n} with new contents), {len(going)} go, {len(dirs)} folders;",
          f"{size / 1e6:.1f} MB, packed {os.path.getsize(packed) / 1e6:.1f} MB, its list {os.path.getsize(f'{a.out}/{name}.list') / 1e3:.0f} KB; lists made again: {' '.join(want) or 'none'}")


if __name__ == "__main__":
    main()
