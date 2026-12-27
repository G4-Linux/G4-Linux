#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Part of portage-unpack.sh: gpkg.py's safe unpacking, ours against Gentoo's.
#   portage-unpack.py OURS/gpkg.py GENTOO/gpkg.py [ARCHIVES]
# 1. every refusal, by what it says; 2. the same with each check taken out, which a test must notice;
# 3. ARCHIVES random hostile archives, where both must do the same; 4. the work doesn't grow with the package.
import importlib.util, io, os, random, re, shutil, stat, sys, tarfile, tempfile
from unittest.mock import patch

OURS, GENTOO = sys.argv[1:3]
ROUNDS = int(sys.argv[3]) if len(sys.argv) > 3 else 3000
W = tempfile.mkdtemp(prefix="portage-unpack.", dir=os.environ.get("TMPDIR", "/var/tmp"))
fails = 0


def check(what, ok, why=""):
    global fails
    print(f"{'PASS' if ok else 'FAIL'} {what}{'' if ok or not why else ': ' + str(why)}")
    fails += not ok


def module(name, source):
    m = importlib.util.module_from_spec(importlib.util.spec_from_loader(name, None))
    exec(compile(source, name, "exec"), m.__dict__)
    m.writemsg = lambda *a, **k: None
    return m


ours_source, gentoo_source = open(OURS).read(), open(GENTOO).read()
ours, gentoo = module("gpkg_ours", ours_source), module("gpkg_gentoo", gentoo_source)


def entry(name, kind=tarfile.REGTYPE, link="", data=b"new", mode=0o644, owner=("", ""), ids=(0, 0), mtime=1000000000):
    i = tarfile.TarInfo(name)
    i.type, i.linkname, i.mode, i.mtime = kind, link, mode, mtime
    (i.uname, i.gname), (i.uid, i.gid) = owner, ids
    i.size = len(data) if kind == tarfile.REGTYPE else 0
    return i, data


FILE = entry
def folder(name, **k): return entry(name, tarfile.DIRTYPE, mode=0o755, **k)
def link(name, to, **k): return entry(name, tarfile.SYMTYPE, to, mode=0o777, **k)
def hard(name, to, **k): return entry(name, tarfile.LNKTYPE, to, **k)


def tree(top):
    r = {}
    for d, ds, fs in os.walk(top):
        for n in [""] + ds + fs:
            p = os.path.join(d, n)
            s = os.lstat(p)
            what = os.readlink(p) if stat.S_ISLNK(s.st_mode) else open(p, "rb").read() if stat.S_ISREG(s.st_mode) else None
            r[os.path.relpath(p, top)] = (oct(s.st_mode), s.st_nlink, what, None if stat.S_ISLNK(s.st_mode) or n == "" and d == top else "now" if s.st_mtime > 1500000000 else int(s.st_mtime))
    return r


def unpack(g, entries, place="t", chowns=None, mode="r|"):
    """Unpack ENTRIES with G beside a folder that's none of its business. (what it raised, the unpacked tree, the other folder's)"""
    top = os.path.join(W, place)
    shutil.rmtree(top, ignore_errors=True)
    dest, outside = os.path.join(top, "dest"), os.path.join(top, "outside")
    os.makedirs(dest), os.makedirs(outside + "/sub")
    with open(outside + "/marker", "wb") as f: f.write(b"theirs")
    os.chmod(outside + "/marker", 0o600)
    for p in ("/marker", "/sub", ""): os.utime(outside + p, (900000000, 900000000))
    data = io.BytesIO()
    with tarfile.open(mode="w", fileobj=data, format=tarfile.PAX_FORMAT) as t:
        for i, content in entries:
            i = i.replace(deep=False)
            i.linkname = i.linkname.replace("@", top)
            t.addfile(i, io.BytesIO(content) if i.isreg() else None)
    data.seek(0)
    def staging(*a, **k):
        os.mkdir(dest + "/staging", 0o700)
        return dest + "/staging"
    note = lambda real: lambda path, u, gr, **k: (chowns.append((os.path.relpath(path, top), u, gr)) if chowns is not None else real(path, u, gr, **k))
    raised = None
    with patch("tempfile.mkdtemp", staging), patch("os.chown", note(os.chown)), patch("os.lchown", note(os.lchown)):
        with tarfile.open(mode=mode, fileobj=data) as t:
            try: g.tar_safe_extract(t, "image").extractall(dest)
            except Exception as e: raised = e
    return raised, tree(dest), tree(outside)


UNTOUCHED = unpack(gentoo, [folder("image")])[2]


def refused(g, says, *entries, by=ValueError):
    e, dest, outside = unpack(g, entries)
    assert isinstance(e, by) and says in str(e), f"{e!r}, not {says!r}"
    assert set(dest) == {"."}, f"left behind: {dest}"
    assert outside == UNTOUCHED, f"changed outside: {outside}"


def twice(g): refused(g, "Duplicate", folder("image"), FILE("image/a"), FILE("image/a"))
def twice_dot(g): refused(g, "Duplicate", FILE("./image/a"), FILE("image/a"))
def twice_far(g): refused(g, "Duplicate", *[FILE(f"image/{i}") for i in range(300)], FILE("image/7"))
def absolute(g): refused(g, "Absolute", folder("image"), FILE("/etc/evil"))
def absolute_inside(g): refused(g, "Absolute", folder("image"), FILE(W + "/t/dest/staging/image/evil"))
def upwards(g):
    for n in ("..", "../x", "image/..", "image/../x", "./../x", "image/a/../../../x"): refused(g, "Path traversal", folder("image"), folder(n))
def device(g):
    for kind in (tarfile.BLKTYPE, tarfile.CHRTYPE, tarfile.FIFOTYPE): refused(g, "Device", folder("image"), entry("image/x", kind))
def hard_unseen(g): refused(g, "Hardlink", folder("image"), hard("image/x", "image/later"), FILE("image/later"))
def hard_outside(g): refused(g, "Hardlink", folder("image"), hard("image/x", "@/outside/marker"))
def through_link(g):
    for to in ("@/outside", "../../../outside"): refused(g, "Symlink", link("image/l", to), FILE("image/l/marker"))
def onto_link(g):
    for n in ("image/./l", "image//l", "./image/l"): refused(g, "Symlink", link("image/l", "@/outside/marker"), FILE(n))
# (the same two in a folder that's already known to be a real one)
def through_link_known(g): refused(g, "Symlink", folder("image"), FILE("image/a"), FILE("image/b"), link("image/l", "@/outside"), FILE("image/l/marker"))
def onto_link_known(g):
    for n in ("image/./l", "image//l", "./image/l"):
        p = os.path.dirname(n)
        refused(g, "Symlink", FILE(p + "/a"), FILE(p + "/b"), link("image/l", "@/outside/marker"), FILE(n))
def folder_onto_link_known(g): refused(g, "Symlink", FILE("image/./a"), FILE("image/./b"), link("image/l", "@/outside"), folder("image/./l"))
def two_links(g): refused(g, "Symlink", link("image/end", "@/outside"), link("image/l", "end"), FILE("image/l/marker"))
def alias_of_folder(g):
    # image/s -> . is inside, so image/s is no real folder: what's under it is looked at in full, each time
    refused(g, "Symlink", link("image/s", "."), FILE("image/s/a"), FILE("image/s/b"), link("image/l", "@/outside/marker"), FILE("image/s/l"))
def alias_turned(g):
    # image/s leads inside, two files go through it, then it's made to lead outside
    refused(g, "Symlink", folder("image/d"), link("image/s", "d"), FILE("image/s/a"), FILE("image/s/b"), link("image/./s", "@/outside"), FILE("image/s/marker"))
def outer_alias_turned(g):
    refused(g, "Symlink", folder("image/d/e"), link("image/s", "d"), FILE("image/s/e/a"), FILE("image/s/e/b"), link("image/./s", "@/outside"), folder("image/s/sub"))
def folder_replaced(g):
    # a real folder can't be made a link: that's what the known ones rest on
    refused(g, "", folder("image/sub"), FILE("image/sub/a"), FILE("image/sub/b"), link("image/./sub", "@/outside"), FILE("image/sub/marker"), by=(OSError, tarfile.TarError, KeyError))
def parent_outside_back_in(g):
    # image/l leads outside, but outside/back leads in again: the parent is what gives it away
    e, dest, outside = unpack(g, [FILE("image/in"), link("image/l", "@/outside"), folder("image/l/sub")])
    assert isinstance(e, ValueError) and outside == UNTOUCHED, repr(e)
    top = W + "/t"
    real = os.mkdir
    def and_back(p, *a, **k):
        real(p, *a, **k)
        if p.endswith("/staging"): os.symlink(p + "/image/in", top + "/outside/back")
    with patch("os.mkdir", and_back): e, dest, outside = unpack(g, [FILE("image/in"), link("image/l", "@/outside"), link("image/l/back", "x")])
    assert isinstance(e, ValueError) and outside["back"][2].endswith("/image/in"), f"{e!r} {outside.get('back')}"
def hard_source_turned(g):
    refused(g, "Symlink", folder("image/d"), link("image/s", "d"), FILE("image/s/marker"), link("image/./s", "@/outside"), hard("image/h", "image/s/marker"))
def hard_to_link(g): refused(g, "Symlink", link("image/l", "@/outside/marker"), hard("image/h", "image/l"))
def hard_moved_link(g): refused(g, "Symlink", FILE("outside/marker"), link("image/deep/er/l", "../../../outside/marker"), hard("image/h", "image/deep/er/l"))
def prefix(g): refused(g, "Symlink", link("image", "@/outside"))
def not_yet_real(g):
    # only a folder that's there, with no link on the way, is taken for a real one
    if not hasattr(g.tar_safe_extract, "_check_member_path"): return
    top = os.path.join(W, "n"); shutil.rmtree(top, ignore_errors=True); os.makedirs(top + "/real/deep")
    os.symlink("loop", top + "/loop"); os.symlink("real", top + "/alias"); open(top + "/file", "w").close()
    x = g.tar_safe_extract(None)
    for n in ("missing/x", "loop/x", "alias/x", "alias/deep/x", "file/x", "real/deep/x", "real/x"): x._check_member_path(top, n)
    assert x._real_dirs == {top + "/real/deep", top + "/real"}, x._real_dirs


def ordinary(g):
    chowns = []
    e, dest, outside = unpack(g, [
        folder("image", owner=("root", "root")), folder("image/bin", owner=("root", "bin"), ids=(77, 78)),
        entry("image/bin/su", mode=0o4711, data=b"su", owner=("root", "nosuchgroup"), ids=(77, 78)),
        hard("image/bin/su2", "image/bin/su", mode=0o4711), link("image/bin/abs", "/usr/lib/x", owner=("nosuchuser", "root"), ids=(77, 78)),
        link("image/lib", "bin"), FILE("image/lib/through"), FILE("image/lib/again"), link("image/dangling", "../nowhere"),
        FILE("image/made/up/folders/x", ids=(5, 6))], chowns=chowns)
    assert e is None, repr(e)
    import grp
    try: b = grp.getgrnam("bin").gr_gid
    except KeyError: b = 78
    at = {p.split("staging/")[1]: ids for p, *ids in chowns}
    if os.geteuid() == 0:
        assert (at["image/bin"], at["image/bin/su"], at["image/bin/abs"], at["image/made/up/folders/x"]) == ([0, b], [0, 78], [77, 0], [5, 6]), at
    assert dest["bin/su"][:3] == ("0o104711", 2, b"su") and dest["bin/abs"][2] == "/usr/lib/x" and dest["dangling"][2] == "../nowhere", dest
    assert dest["lib"][2] == "bin" and dest["bin/through"][2] == b"new" and dest["bin/again"][3] == 1000000000 and outside == UNTOUCHED, dest


TESTS = [twice, twice_dot, twice_far, absolute, absolute_inside, upwards, device, hard_unseen, hard_outside, through_link, onto_link, through_link_known,
         onto_link_known, folder_onto_link_known, two_links, alias_of_folder, alias_turned, outer_alias_turned, folder_replaced, parent_outside_back_in,
         hard_source_turned, hard_to_link, hard_moved_link, prefix, not_yet_real, ordinary]


def failing(g):
    r = []
    for t in TESTS:
        try: t(g)
        except AssertionError as e: r.append((t.__name__, str(e)[:200]))
        except Exception as e: r.append((t.__name__, f"{type(e).__name__}: {e}"[:200]))
    return r


bad = failing(gentoo)
check(f"Gentoo's own passes the {len(TESTS)} tests: they ask for nothing new", not bad, bad)
bad = failing(ours)
check(f"ours passes the {len(TESTS)} tests: every refusal, by what it says, with nothing left behind and nothing changed outside", not bad, bad)

# Each check taken out, by the words of the source.
OUT = {
    "a name that's there already": ("if (name in self.file_list) or (", "if ("),
    "...and with ./ before it": (' or (os.path.join(".", name) in self.file_list)', ""),
    "every name kept": ("self.file_list.add(member.name)", "self.file_list.add(member.name) if len(self.file_list) < 3 else None"),
    "an absolute path": ('if name.startswith("/"):', "if False:"),
    "..": ('if ".." in name.split("/"):', "if False:"),
    "a device": ("if member.isdev():", "if False:"),
    "a hard link to a name not seen": ("if member.islnk() and (member.linkname not in self.file_list):", "if False:"),
    "the parent and the name": ("        self._check_member_path(extract_dir, name)\n", ""),
    "the parent": ("real_root, real_parent = self._check_symlink_path(root, name_parent)", "real_root, real_parent = os.path.realpath(root), os.path.realpath(parent)"),
    "the name, in a folder not known": ("        self._check_symlink_path(root, name)\n        if real_parent", "        if real_parent"),
    "the name, in a known folder": ("if stat.S_ISLNK(mode):", "if False:"),
    "a known folder has no link on the way": ("if real_parent == os.path.normpath(\n            os.path.join(real_root, name_parent)\n        ) and os.path.isdir(parent):", "if os.path.isdir(parent):"),
    "a known folder is there": (") and os.path.isdir(parent):", "):"),
    "a hard link's source": ("        self._check_symlink_path(root, member.linkname)\n", ""),
    "a hard link to a link, from its new place": ("if os.path.islink(source):", "if False:"),
    "a hard link at all": ("        if member.islnk():\n            self._check_hardlink(extract_dir, member)\n", ""),
    "the prefix": ("            self._check_symlink_path(temp_dir.name, self.prefix)\n", ""),
    "an owner that isn't known here keeps the number": ("self._ids[key] = None", "self._ids[key] = 0"),
}
for what, (a, b) in OUT.items():
    n = ours_source.count(a)
    if n != 1: check(f"without: {what}", False, f"its words are there {n} times"); continue
    bad = failing(module("gpkg_without", ours_source.replace(a, b)))
    check(f"a test notices when this is missing: {what} ({', '.join(n for n, _ in bad)})", bool(bad))

# Random archives: a few names, over and over, in every spelling, so that they get in each other's way.
random.seed(27)
def some_name():
    parts = [random.choice(("a", "b", "c", "d")) for _ in range(random.choice((1, 1, 2, 2, 3)))]
    if random.random() < .15: parts.insert(random.randrange(len(parts) + 1), random.choice((".", "", ".", "..")))
    return random.choice(("image/", "image/", "image/", "image/", "./image/", "", "image//")) + "/".join(parts)
def some_entry(names):
    n = some_name() if random.random() < .9 or not names else random.choice(names)
    r = random.random(); names.append(n)
    who = dict(owner=(random.choice(("root", "nobody", "nosuch", "")), random.choice(("root", "daemon", "nosuch", ""))), ids=(random.randrange(3), random.randrange(3)))
    if r < .42: return FILE(n, data=b"%d" % random.randrange(9), mode=random.choice((0o644, 0o755, 0o4755)), mtime=random.randrange(10**9), **who)
    if r < .64: return folder(n, mtime=random.randrange(10**9), **who)
    if r < .9:
        return link(n, random.choice(("a", "b", "c", "d", ".", "..", "../a", "../b", "a/b", "../../c", "nowhere", "../..", "../../..", "../../../outside", "../../../../outside", "@/outside",
                                      "@/outside/marker", "@/dest/staging/image", "@/dest/staging/image/a", "@/dest", "/")), **who)
    if r < .985: return hard(n, random.choice(names) if random.random() < .95 else "image/zz", **who)
    return entry(n, random.choice((tarfile.CHRTYPE, tarfile.FIFOTYPE, b"Z")), **who)

seen, through, differ = {}, 0, None
for i in range(ROUNDS):
    names = []; es = [some_entry(names) for _ in range(random.choice((3, 6, 10, 16, 25)))]
    got = []
    for g in (gentoo, ours):
        chowns = []; e, dest, outside = unpack(g, es, chowns=chowns)
        got.append((type(e).__name__, getattr(e, "errno", None), re.sub(r"0x[0-9a-f]+", "", str(e)), dest, outside, chowns))
    if got[0] != got[1]: differ = (es, got); break
    k = got[0][2].split(".")[0].split("] ")[-1].split(":")[0] if got[0][0] != "NoneType" else "unpacked"
    seen[k] = seen.get(k, 0) + 1; through += len(got[0][5]) if k == "unpacked" else 0
check(f"{ROUNDS} random archives: ours and Gentoo's raise the same, write the same, inside and outside, and give the same owners", differ is None,
      differ and ([(a.name, a.type, a.linkname) for a, _ in differ[0]], differ[1][0][:3], differ[1][1][:3]))
print("     " + ", ".join(f"{v} {k}" for k, v in sorted(seen.items(), key=lambda x: -x[1])[:9]))
check("...with every kind of refusal among them, and whole archives too", all(seen.get(k) for k in ("unpacked", "Duplicate files detected", "Symlink escape detected",
      "Path traversal detected", "Device file detected", "Hardlink escape detected")), seen)

def work(g, n):
    """How often paths are resolved, and links looked for, with N files in one folder."""
    count = [0]; real = os.path.realpath
    def counted(*a, **k): count[0] += 1; return real(*a, **k)
    with patch("os.path.realpath", counted): e, *_ = unpack(g, [folder("image")] + [FILE(f"image/{i}") for i in range(n)])
    assert e is None, e
    return count[0]
few, many = work(ours, 50), work(ours, 1000)
check(f"1000 files in a folder resolve no more paths than 50: {many} and {few} (Gentoo's: {work(gentoo, 1000)})", many == few)
check("the names are looked up, not searched through", isinstance(ours.tar_safe_extract(None).file_list, (set, dict)))

shutil.rmtree(W)
print(f"portage-unpack: {fails} failed")
sys.exit(fails != 0)
