#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""g4-backup, treated badly. In the forge VM, as root, on loop files and folders of its own only:
  bin/forge run scripts/tests/backup-engine.sh [--sanitize] [TEST...]
The disk is a loop file with a device-mapper linear map over it, so it can be "unplugged": the map is replaced
by one that fails everything, as a USB disk pulled out does."""
import fcntl, glob, hashlib, os, random, re, resource, shutil, signal, stat, struct, subprocess, sys, time, traceback

T = os.environ["G4B_DIR"]
ENGINE = os.environ["G4B_ENGINE"]
ROOT = T + "/root"
HOMES = T + "/homes"
IMG = T + "/disk.img"
MNT = T + "/mnt"
DM = "g4backup%d%s" % (os.getpid(), os.urandom(2).hex())     # (in a system of its own two runs can have the same number)
SHUT = not os.access("/run/udev/data", os.W_OK)     # in a system of the test's own (isolate.sh --disks): udev is the VM's, and only to be read
DEV = "/dev/mapper/" + DM
seed = int(os.environ.get("G4B_SEED", random.randrange(1 << 30)))
rnd = random.Random(seed)
passed = failed = 0
A, B = 1000, 1001


# (what a short-lived tool still holds when it ends isn't a fault: only wrong use of memory is)
os.environ["ASAN_OPTIONS"] = "detect_leaks=0:abort_on_error=0"

def ok(cond, what, extra=""):
    global passed, failed
    if cond:
        passed += 1
        print("PASS ", what, flush=True)
    else:
        failed += 1
        print("FAIL ", what, extra, flush=True)
        try:
            with open(ROOT + "/var/log/g4-backup.log", errors="replace") as f:     # (what the engine says of it)
                print("".join("      | " + l for l in f.readlines()[-12:]), end="", flush=True)
        except OSError:
            pass
    return cond


def sh(*a, check=True, **k):
    dm = a[0] == "dmsetup"
    if dm and SHUT:       # udev gives a map its name, but dmsetup never hears from in here that it's done: so it's looked for
        a = ("dmsetup", "--noudevsync", *a[1:])
    r = subprocess.run(a, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="surrogateescape", **k)
    if check and r.returncode:
        raise SystemExit("%s: %s" % (a, r.stdout))
    if dm and SHUT and a[2] in ("create", "resume"):
        until = time.time() + 10
        while not os.path.islink("/dev/mapper/" + a[3]) and time.time() < until:
            time.sleep(.02)
        time.sleep(.1)
        subprocess.run(["udevadm", "settle"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return r.stdout


class R:
    pass


def g4(*a, uid=None, inp=None):
    env = {"PATH": os.environ["PATH"], "ASAN_OPTIONS": "detect_leaks=0:abort_on_error=0"}
    if uid is not None:
        env["PKEXEC_UID"] = str(uid)
    p = subprocess.run([ENGINE, *a], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env, input=inp)
    r = R()
    r.st, r.out, r.err = p.returncode, p.stdout.decode("utf8", "surrogateescape"), p.stderr.decode("utf8", "surrogateescape")
    if "Sanitizer" in r.err or "runtime error" in r.err:
        ok(False, "sanitizer: " + " ".join(a), r.err[:3000])
    return r


def state():
    return dict(l.split("=", 1) for l in g4("status").out.splitlines() if "=" in l)


# ---- the disk ----
# (Mac OS Extended's formatter: this machine's, or the build root's, which only reads)
BR = os.environ.get("G4B_BR", "")
HFS = ["mkfs.hfsplus"] if shutil.which("mkfs.hfsplus") else [shutil.which("qemu-ppc") or shutil.which("qemu-ppc-static") or "", "-L", BR, BR + "/sbin/mkfs.hfsplus"]
loop = None


def table(kind):
    n = os.path.getsize(IMG) // 512
    return "0 %d linear %s 0" % (n, loop) if kind == "linear" else "0 %d error" % n


def new_disk(mb, fs="ext4", opts=()):
    global loop
    end_disk()
    with open(IMG, "wb") as f:
        f.truncate(mb << 20)
    if fs == "ext4":
        sh("mkfs.ext4", "-q", "-F", "-L", "Spare Disk", *opts, IMG)
    elif fs == "vfat":
        sh("mkfs.vfat", "-n", "STICK", IMG)
    elif fs == "exfat":
        sh("mkfs.exfat", "-L", "STICK", IMG)
    elif fs == "hfsplus":
        sh(*HFS, "-v", "STICK", IMG)
    loop = sh("losetup", "--show", "-f", IMG).strip()
    sh("dmsetup", "create", DM, "--table", table("linear"))
    settle()
    return uuid()


def settle():
    sh("udevadm", "trigger", "--action=change", "--name-match=" + os.path.realpath(DEV), check=False)
    sh("udevadm", "settle", check=False)


def uuid():
    for _ in range(20):
        u = sh("blkid", "-p", "-o", "value", "-s", "UUID", DEV, check=False).strip()
        if u:
            return u
        time.sleep(.2)
    raise SystemExit("no UUID on " + DEV)


def detach(lo, img):
    """Lets go of a loop device, if it's (still) this file's: where many are at work, its number can be somebody else's by now"""
    if any(l.startswith(lo + ":") for f in (img, img + ".first", img + ".second") if os.path.exists(f) for l in sh("losetup", "-j", f, check=False).splitlines()):
        sh("losetup", "-d", lo, check=False)


def end_disk():
    global loop
    if os.path.ismount(MNT):
        sh("umount", MNT)
    if loop:
        for _ in range(50):
            if "g4b" not in sh("dmsetup", "remove", DM, check=False) and not os.path.exists(DEV):
                break
            time.sleep(.2)
        detach(loop, IMG)
        loop = None


GONE = ROOT + "/disk-gone"         # (the map keeps its size, by which the engine knows that a disk has gone: this says so in its place)


def unplug():
    sh("dmsetup", "suspend", "--noflush", "--nolockfs", DM)
    sh("dmsetup", "load", DM, "--table", table("error"))
    sh("dmsetup", "resume", DM)
    with open(GONE, "w"):
        pass


def plug():
    """As a new device: nothing the kernel remembered of it is kept"""
    global loop
    if os.path.exists(GONE):
        os.unlink(GONE)
    for _ in range(100):
        sh("dmsetup", "remove", DM, check=False)
        if not os.path.exists(DEV):
            break
        time.sleep(.2)
    else:
        raise SystemExit("the disk is still in use")
    detach(loop, IMG)
    loop = sh("losetup", "--show", "-f", IMG).strip()
    sh("dmsetup", "create", DM, "--table", table("linear"))
    settle()


class mounted:
    def __init__(self, ro=True):
        self.ro = ro

    def __enter__(self):
        os.makedirs(MNT, exist_ok=True)
        # (a restore or a look, done as someone else, lets go of the disk a moment after it ends)
        for i in range(20):
            out = sh("mount", "-o", "ro" if self.ro else "rw", DEV, MNT, check=False)
            if os.path.ismount(MNT):
                return MNT
            time.sleep(.2)
        raise SystemExit(out)

    def __exit__(self, *a):
        sh("umount", MNT)


def mac():
    """This Mac's folder on the disk: the one that was chosen (the power cut as one was made can have left another, with nothing in it)"""
    d = MNT + "/G4 Linux Backups"
    try:
        own = re.search(r"^folder=(.+)$", open(ROOT + "/etc/g4linux/backup.conf").read(), re.M)[1]
        if os.path.isdir(d + "/" + own):
            return d + "/" + own
    except (OSError, TypeError):
        pass
    return d + "/" + [x for x in os.listdir(d) if x != "format"][0]


def snaps():
    r = g4("list")
    return [l.split()[0] for l in r.out.splitlines()]


# ---- comparing trees, exactly ----
def look(top, content=True, blocks=False, times=True):
    top = os.fsencode(top)
    out, links = {}, {}
    todo = [b""]
    while todo:
        rel = todo.pop()
        p = os.path.join(top, rel) if rel else top
        s = os.lstat(p)
        e = {"mode": s.st_mode, "uid": s.st_uid, "gid": s.st_gid}
        if times:
            e["mtime"] = s.st_mtime_ns
        e["xattr"] = {x: os.getxattr(p, x, follow_symlinks=False) for x in os.listxattr(p, follow_symlinks=False)}
        if stat.S_ISDIR(s.st_mode):
            todo += [os.path.join(rel, n) for n in os.listdir(p)]
        elif stat.S_ISLNK(s.st_mode):
            e["to"] = os.readlink(p)
        elif stat.S_ISREG(s.st_mode):
            e["size"] = s.st_size
            if content:
                h = hashlib.sha256()
                # (where each block that isn't all zeros is, and what's in it: a hole reads as zeros)
                with open(p, "rb") as f:
                    at = 0
                    while at < s.st_size:
                        try:
                            at = os.lseek(f.fileno(), at, os.SEEK_DATA) >> 20 << 20
                        except OSError:
                            break
                        f.seek(at)
                        b = f.read(1 << 20)
                        if b.strip(b"\0"):
                            h.update(b"%d:" % at + b)
                        at += 1 << 20
                e["sha"] = h.digest()
            if blocks:
                e["blocks"] = s.st_blocks
        if not stat.S_ISDIR(s.st_mode):
            links.setdefault(s.st_ino, []).append(rel)
        out[rel] = e
    for names in links.values():
        for n in names:
            out[n]["with"] = sorted(names)
    return out


def differ(a, b, skip=()):
    r = []
    for k in sorted(set(a) | set(b)):
        if any(k == s or k.startswith(s + b"/") for s in skip):
            continue
        if a.get(k) != b.get(k):
            x, y = a.get(k), b.get(k)
            r.append((k, "missing" if y is None else "extra" if x is None else {f: (x.get(f), y.get(f)) for f in x if x.get(f) != y.get(f)}))
    return r


# ---- home folders ----
def put(path, data, uid=A, mode=0o644, mtime=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.lexists(path):
        os.unlink(path)
    with open(path, "wb") as f:
        f.write(data)
    os.chown(path, uid, uid)
    os.chmod(path, mode)
    if mtime:
        os.utime(path, ns=(mtime, mtime))


def fresh_homes(files=60, big=0):
    shutil.rmtree(HOMES, ignore_errors=True)
    shutil.rmtree(ROOT, ignore_errors=True)
    for d in ("/etc/g4linux", "/var/lib", "/var/log", "/run", "/usr/local/bin", "/sys/class/power_supply/ac"):
        os.makedirs(ROOT + d)
    a, b = HOMES + "/aroha", HOMES + "/ben"
    with open(ROOT + "/etc/passwd", "w") as f:
        f.write("root:x:0:0::/root:/bin/sh\nsshd:x:22:22::/var/empty:/bin/false\n"
                "aroha:x:1000:1000:Aroha Ngata,,,:%s:/bin/bash\nben:x:1001:1001:Ben:%s:/bin/bash\nghost:x:1002:1002::/nowhere:/bin/false\n" % (a, b))
    put(ROOT + "/etc/shadow", b"secret\n", 0, 0o600)
    put(ROOT + "/etc/hwid", b"x", 0)
    put(ROOT + "/etc/machine-id", b"0123456789abcdef\n", 0)
    power(True)
    for u, h in ((A, a), (B, b)):
        os.makedirs(h)
        for i in range(files):
            put("%s/Documents/folder %d/file %d.txt" % (h, i % 7, i), rnd.randbytes(rnd.randrange(0, 40000)), u, 0o640)
        for i in range(big):
            put("%s/Pictures/%d.raw" % (h, i), rnd.randbytes(1 << 20), u)
        put(h + "/.cache/junk", b"junk" * 1000, u)
        put(h + "/.local/share/Trash/files/old", b"old", u)
        for d, _, _ in os.walk(h):
            os.chown(d, u, u)
        os.chmod(h, 0o700)
    return a, b


def power(on):
    d = ROOT + "/sys/class/power_supply/ac/"
    for n, v in (("type", "Mains\n"), ("online", "1\n" if on else "0\n")):
        with open(d + n, "w") as f:
            f.write(v)


def clock(off):
    with open(ROOT + "/clock", "w") as f:
        f.write(str(off))


SKIP = (b".cache/junk", b".local/share/Trash/files")


def same_as_backup(home, login, snap, what, skip=SKIP):
    with mounted():
        d = differ(look(home), look("%s/%s/home/%s" % (mac(), snap, login)), skip)
    return ok(not d, what, d[:4])


# ---- the tests ----
def t_choose():
    fresh_homes(3)
    u = new_disk(64, "vfat")
    before = hashlib.sha256(open(IMG, "rb").read()).digest()
    r = g4("setup", u)
    ok(r.st and "format" in r.err, "a FAT disk is refused, and why", r.err)
    sh("sync")
    ok(before == hashlib.sha256(open(IMG, "rb").read()).digest(), "and not a byte of it changed")
    u = new_disk(64, "exfat")
    ok(g4("setup", u).st, "an exFAT disk is refused")
    ok("ext4" in g4("disks").out and "usable=0" in g4("disks").out, "disks says what to do about it")
    sysuuid = sh("findmnt", "-no", "UUID", "/").strip()
    r = g4("setup", sysuuid)
    ok(r.st and "runs from" in r.err, "the disk the Mac runs from is refused", r.err)
    ok(g4("setup", "no-such-disk").st == 5, "a disk that isn't here: says so")
    ok(g4("run").st == 5, "nothing chosen: run says so")
    r = g4("run", "--auto")
    ok(r.st == 0 and not r.err, "nothing chosen: --auto is quiet")
    u = new_disk(64)
    with mounted(False) as m:
        os.makedirs(m + "/G4 Linux Backups")
        put(m + "/G4 Linux Backups/mine.txt", b"mine")
    r = g4("setup", u)
    with mounted() as m:
        ok(r.st and os.listdir(m + "/G4 Linux Backups") == ["mine.txt"], "somebody's own folder of that name is left alone", r.err)
    with mounted(False) as m:
        shutil.rmtree(m + "/G4 Linux Backups")
        os.makedirs(T + "/elsewhere", exist_ok=True)
        os.symlink(T + "/elsewhere", m + "/G4 Linux Backups")
    r = g4("setup", u)
    ok(r.st and not os.listdir(T + "/elsewhere"), "a link in its place isn't followed", r.err)
    ok(g4("setup", u, "--every", "hourly").st == 2 and g4("set", "every=;x").st in (2, 5), "nonsense settings refused")


def odd_things(a, sparse=300 << 20):
    d = a + "/odd"
    os.makedirs(d)
    big = b"x" * 255
    for i, n in enumerate([b"new\nline", b"tab\tand\\back\\#012slash", b" lead and trail ", b"-rf", b"--delete", b"*", b"[a]?*", b"\xff\xfe bad utf8",
                           "M\u0101ori \u2603 e\u0301".encode(), b"quote'\"$(id)`id`", b"%C=%n", b"=x", b"#c", b"; c", b"a\rb", b"\x01\x7f", big,
                           b"file has vanished: x", b"No space left on device (28)", b"\\134", b"x:y", b"@", b"~"]):
        put(os.fsencode(d) + b"/" + n, b"odd %d" % i + n)
    deep = d
    while len(deep) < 3000:
        deep += "/" + "d" * 200
        os.makedirs(deep)
    put(deep + "/bottom", b"deep")
    put(d + "/empty", b"")
    put(d + "/suid", b"s", A, 0o4755)
    put(d + "/unreadable", b"no", A, 0o000)
    put(d + "/root's", b"r", 0, 0o600)
    put(d + "/1969", b"old", A, 0o644, -86400 * 10 ** 9 + 123456789)
    put(d + "/2100", b"new", A, 0o644, 4102444800 * 10 ** 9 + 987654321)
    put(d + "/link1", b"linked" * 5000)
    os.makedirs(d + "/sub", 0o500)
    os.link(d + "/link1", d + "/sub/link2")
    os.link(d + "/link1", d + "/link3")
    os.symlink("nowhere\nat all", d + "/broken")
    os.symlink("/etc/shadow", d + "/abs")
    os.symlink(b"\xff", os.fsencode(d) + b"/badlink")
    os.lchown(d + "/abs", A, A)
    os.mkfifo(d + "/fifo", 0o600)
    s = subprocess.run([sys.executable, "-c", "import socket,sys;socket.socket(socket.AF_UNIX).bind('s')"], cwd=d)
    os.setxattr(d + "/link1", "user.xdg.tags", b"Red,\x00\xff")
    os.setxattr(d + "/sub", "user.g4.view", b"list")
    # an ACL: user 1001 may read (version 2, little-endian on every machine)
    import struct
    acl = struct.pack("<I", 2) + b"".join(struct.pack("<HHI", t, p, i) for t, p, i in
          ((1, 6, 0xffffffff), (2, 4, 1001), (4, 4, 0xffffffff), (16, 4, 0xffffffff), (32, 0, 0xffffffff)))
    put(d + "/acl", b"acl")
    os.setxattr(d + "/acl", "system.posix_acl_access", acl)
    with open(d + "/sparse", "wb") as f:
        f.write(b"start")
        f.seek(sparse)
        f.write(b"end")
    os.chown(d + "/sparse", A, A)
    os.utime(d + "/sub", ns=(10 ** 18 + 1, 10 ** 18 + 1))


HOLE = int(os.environ.get("G4B_HOLE_MB", "5000")) << 20     # (over 4 GB, unless it's the sanitized engine, which is slow)


def t_exact():
    a, b = fresh_homes()
    odd_things(a, HOLE)
    u = new_disk(900)
    with mounted(False) as m:
        put(m + "/holiday.mov", rnd.randbytes(300000), 501)
        os.symlink("x", m + "/l")
        outside = look(m)
    r = g4("setup", u, "--system", "yes")
    ok(r.st == 0, "a disk is chosen", r.err)
    r = g4("run")
    ok(r.st == 0, "the first backup", r.err)
    ok(state()["result"] == "ok" and state()["problems"] == "0", "no problems", (state(), g4("problems").out))
    s1 = snaps()[-1]
    same_as_backup(a, "aroha", s1, "every file, name, owner, mode, time, link, tag and ACL is the same (aroha)")
    same_as_backup(b, "ben", s1, "and ben's")
    with mounted() as m:
        d = "%s/%s" % (mac(), s1)
        ok(not os.path.exists(d + "/home/aroha/.cache/junk") and not os.listdir(d + "/home/aroha/.local/share/Trash"), "caches and the Trash are left out")
        ok(os.stat(d + "/home/aroha/odd/sparse").st_blocks < 100, "a %d MB file with a hole keeps its hole" % (HOLE >> 20))
        ok(open(d + "/system/etc/shadow").read() == "secret\n" and os.stat(d + "/system/etc/shadow").st_mode & 0o777 == 0o600, "the system's settings are in it")
        ok(os.stat(m + "/G4 Linux Backups").st_mode & 0o777 == 0o700, "only an administrator can open the backups directly")
        now = look(m)
        now = {k: v for k, v in now.items() if not k.startswith(b"G4 Linux Backups") and k != b""}
        was = {k: v for k, v in outside.items() if k != b""}
        ok(now == was, "nothing else on the disk changed")
    r = g4("verify")
    ok(r.st == 0, "verify agrees", r.out + r.err)

    # a second one: linked where nothing changed; the first never touched
    with mounted():
        first = look("%s/%s" % (mac(), s1), blocks=True)
    os.chmod(a + "/Documents/folder 1/file 1.txt", 0o600)
    os.utime(a + "/Documents/folder 2/file 2.txt", ns=(5, 5))
    os.setxattr(a + "/Documents/folder 3/file 3.txt", "user.xdg.tags", b"Blue")
    os.chown(a + "/Documents/folder 4/file 4.txt", A, B)
    put(a + "/Documents/folder 5/file 5.txt", b"changed")
    os.unlink(a + "/Documents/folder 6/file 6.txt")
    os.unlink(a + "/odd/link3")
    os.rename(b + "/Documents/folder 1", b + "/Documents/renamed")
    fair = 4096 + sum(os.path.getsize(f) for f in glob.glob(b + "/Documents/renamed/*") + ["%s/Documents/folder %d/file %d.txt" % (a, i, i) for i in range(1, 6)])
    r = g4("run")
    s2 = snaps()[-1]
    ok(r.st == 0 and s2 != s1, "a second backup", r.err)
    same_as_backup(a, "aroha", s2, "the same again after changes to modes, times, tags, groups, names and links")
    same_as_backup(b, "ben", s2, "and ben's")
    with mounted():
        def links(x):
            for v in x.values():
                v.pop("with", None)
            return x
        ok(links(look("%s/%s" % (mac(), s1), blocks=True)) == links(first), "the first backup hasn't changed at all")
        x, y = ("%s/%s/home/aroha/Documents/folder 0/file 0.txt" % (mac(), s) for s in (s1, s2))
        ok(os.stat(x).st_ino == os.stat(y).st_ino, "an unchanged file is kept once")
    ok(int(state()["new-bytes"]) <= fair, "only what changed was copied", (state()["new-bytes"], fair))
    ok(g4("verify", "--all").st == 0, "verify --all agrees")

    # the same size, in the same second
    p = a + "/Documents/quick.txt"
    now = time.time_ns() // 10 ** 9 * 10 ** 9
    put(p, b"one", mtime=now + 1000)
    g4("run")
    put(p, b"two", mtime=now + 2000)
    g4("run")
    with mounted():
        ok(open("%s/%s/home/aroha/Documents/quick.txt" % (mac(), snaps()[-1])).read() == "two", "a change within the same second, to the same size, is a change")

    # leaving a folder out
    os.makedirs(a + "/.config/g4linux")
    put(a + "/.config/g4linux/backup-leave-out", b"odd/*\nDocuments/folder 3\n../ben\n/etc\nodd/tab\\011and\\134back\\134#012slash\n")
    g4("run")
    with mounted():
        h = "%s/%s/home/aroha/" % (mac(), snaps()[-1])
        ok(not os.path.exists(h + "Documents/folder 3") and os.path.exists(h + "Documents/folder 2"), "a folder left out is left out, others aren't")
        ok(not os.path.lexists(h + "odd/*") and os.path.lexists(h + "odd/[a]?*"), "a name with a wildcard in it means only itself")
        ok(not os.path.lexists(h + "odd/tab\tand\\back\\#012slash"), "and one with a tab and backslashes")


def t_restore():
    a, b = fresh_homes()
    odd_things(a)
    u = new_disk(900)
    g4("setup", u)
    g4("run")
    s1 = snaps()[-1]
    orig = look(a)
    put(a + "/Documents/folder 1/file 1.txt", b"newer version")
    r = g4("restore", s1, "Documents/folder 1/file 1.txt", uid=A)
    ok(r.st == 6 and open(a + "/Documents/folder 1/file 1.txt").read() == "newer version", "a file that's there isn't replaced without saying so", r.err)
    r = g4("restore", s1, "Documents/folder 1/file 1.txt", "--keep-both", uid=A)
    kept = [n for n in os.listdir(a + "/Documents/folder 1") if "(from " in n]
    ok(r.st == 0 and len(kept) == 1 and kept[0].endswith(").txt"), "--keep-both puts it beside", (r.err, kept))
    r = g4("restore", s1, "Documents/folder 1/file 1.txt", "--replace", uid=A)
    e = look(a + "/Documents/folder 1")[b"file 1.txt"]
    ok(r.st == 0 and e == orig[b"Documents/folder 1/file 1.txt"] | {"with": [b"file 1.txt"]}, "--replace: the old one, exactly", (r.err, e))
    trash = a + "/.local/share/Trash/files/file 1.txt"
    ok(os.path.exists(trash) and open(trash).read() == "newer version" and os.stat(trash).st_uid == A, "and the one it replaced is in the Trash")
    info = open(a + "/.local/share/Trash/info/file 1.txt.trashinfo").read()
    ok("Documents/folder%201/file%201.txt" in info, "where it can be put back from", info)
    shutil.rmtree(a + "/odd", ignore_errors=True)
    r = g4("restore", s1, "odd", "--user", "aroha")
    got = {k: v for k, v in look(a).items() if k.startswith(b"odd")}
    # (whoever owned it: what comes back is hers, and no program runs as its owner)
    hers = {k: dict(v, uid=A, gid=A, mode=v["mode"] & (~0o6000 if stat.S_ISREG(v["mode"]) else ~0)) for k, v in orig.items()}
    d = differ({k: v for k, v in hers.items() if k.startswith(b"odd")}, got)
    ok(r.st == 0 and not d, "a folder, by an administrator: byte for byte, with modes, times, links, tags, and all of it hers", (r.err, d[:3]))
    ok(os.stat(a + "/odd/sparse").st_blocks < 100, "holes and all")
    subprocess.run(["rm", "-rf", a + "/odd"])
    r = g4("restore", s1, "odd", uid=A)
    lost = {l[8:] for l in r.out.splitlines() if l.startswith("missing ")}
    d = [x for x in differ({k: v for k, v in hers.items() if k.startswith(b"odd")}, {k: v for k, v in look(a).items() if k.startswith(b"odd")}) if os.fsdecode(x[0]) not in lost and not x[0].startswith((b"odd/sub/", b"odd/link"))]
    ok(r.st == 10 and {"odd/root's", "odd/unreadable"} <= lost and len(lost) < 5 and not [n for n in os.listdir(a) if n.startswith(".g4-restore")] and not d,
       "by aroha: all but what aroha can't read, which is named", (r.st, lost, d[:3], r.err[:600]))
    # everything, into a folder
    os.makedirs(T + "/out", exist_ok=True)
    os.chown(T + "/out", A, A)
    r = g4("restore", s1, ".", "--to", T + "/out", "--user", "aroha")
    new = [n for n in os.listdir(T + "/out")]
    d = differ(hers, look(T + "/out/" + new[0]), SKIP) if new else "nothing"
    ok(r.st == 0 and not d, "the whole home folder into another folder, exactly", (r.err, d[:3]))
    subprocess.run(["rm", "-rf", T + "/out"])
    # everything, back over the top, as ben
    borig = look(b)
    put(b + "/Documents/folder 2/file 2.txt", b"ben's newer", B)
    put(b + "/Documents/made since.txt", b"since", B)
    subprocess.run(["rm", "-rf", b + "/Documents/folder 3"])
    r = g4("restore", s1, ".", "--merge", uid=B)
    now = look(b, times=True)
    aside = [n for n in os.listdir(b) if n.startswith("Before Restoring")]
    d = [x for x in differ(borig, now, SKIP) if not x[0].startswith(b"Before Restoring") and x[0] not in (b"", b"Documents/made since.txt")]
    ok(r.st == 0 and not d and open(b + "/Documents/made since.txt").read() == "since", "the whole home folder over the one there: all of it back, and nothing newer deleted", (r.err, d[:3]))
    ok(len(aside) == 1 and open("%s/%s/Documents/folder 2/file 2.txt" % (b, aside[0])).read() == "ben's newer", "what it replaced is put aside", aside)
    # odd arguments
    for bad in ("../ben/Documents", "/etc/passwd", "Documents/../../ben", "", "Documents//x", "Documents/"):
        ok(g4("restore", s1, bad, uid=A).st == 2, "path %r refused" % bad)
    ok(g4("restore", "../../x", "Documents", uid=A).st == 2, "a backup's name with .. refused")
    ok(g4("restore", s1, "Documents", "--user", "ben", uid=A).st == 1, "aroha can't ask for ben's")
    ok(g4("restore", s1, "not there", uid=A).st == 1, "something that isn't in it: says so")
    r = g4("restore", s1, "Documents", "--to", b, uid=A)
    ok(r.st == 1 and not os.path.exists(b + "/Documents/aroha"), "aroha can't write in ben's home", r.err)
    os.symlink(b, a + "/trap")
    ok(g4("restore", s1, "Documents", "--to", a + "/trap", uid=A).st != 0, "nor through a link to it")


def t_everything():
    """A whole home folder: backed up, deleted, put back, and compared with what it was"""
    a, b = fresh_homes(80)
    odd_things(a)
    locked_things(a)
    for d, ds, fs in os.walk(a):
        for n in ds + fs:
            os.lchown(d + "/" + n, A, A)            # (chown takes set-user-ID away: put it back)
    os.chmod(a + "/odd/suid", 0o4755)
    put(a + "/odd/sgid", b"s", A, 0o2755)
    os.chown(a + "/Documents/folder 2/file 2.txt", A, 1500)     # (a group that isn't aroha's own)
    os.chmod(a + "/Documents/folder 3", 0o2770)
    os.chmod(a + "/Documents", 0o1755)
    was = look(a)
    kinds = (sum(stat.S_ISREG(e["mode"]) for e in was.values()), sum(stat.S_ISDIR(e["mode"]) for e in was.values()),
             sum(stat.S_ISLNK(e["mode"]) for e in was.values()), sum(len(e["xattr"]) for e in was.values()))
    g4("setup", new_disk(900))
    r = g4("run")
    ok(r.st == 0 and state()["problems"] == "0", "everything in it backed up (%d files, %d folders, %d links, %d tags and access lists)" % kinds, (r.err, g4("problems").out))
    s = snaps()[-1]
    same_as_backup(a, "aroha", s, "the backup is the same as it was")
    for who, how in ((A, "by aroha"), (None, "by an administrator")):
        for n in os.listdir(a):
            (shutil.rmtree if os.path.isdir(a + "/" + n) and not os.path.islink(a + "/" + n) else os.unlink)(a + "/" + n)
        ok(not os.listdir(a), "all of it deleted")
        r = g4("restore", s, ".", "--merge", uid=who) if who else g4("restore", s, ".", "--merge", "--user", "aroha")
        now = look(a)
        # what one person can't give: a group that isn't theirs
        ok(stat.S_IMODE(now[b"odd/suid"]["mode"]) == 0o755 and stat.S_IMODE(now[b"odd/sgid"]["mode"]) == 0o755, "a program that ran as its owner or group doesn't any more",
           [oct(now[x]["mode"]) for x in (b"odd/suid", b"odd/sgid")])
        d = [x for x in differ(was, now, SKIP) if not (x[0] in (b"odd/suid", b"odd/sgid") and set(x[1]) == {"mode"})]
        fair = [x for x in d if x[0] == b"Documents/folder 2/file 2.txt" and set(x[1]) == {"gid"}]
        if who:                                 # (one that even its owner can't read stays in the backup, and is named)
            fair += [x for x in d if x == (b"odd/unreadable", "missing")]
            ok(r.st == 10 and [l for l in r.out.splitlines() if l.startswith("missing")] == ["missing odd/unreadable"], "all but the one aroha has no permission to read, which is named", (r.st, r.err[-400:]))
        ok(r.st == (10 if who else 0) and not [x for x in d if x not in fair],
           "put back %s: the same names, contents, dates, owner, permissions, tags, access lists, links and holes" % how, (r.st, d[:6], r.err[-400:]))
        ok(now[b"Documents/folder 2/file 2.txt"]["gid"] == A, "but a file of a group aroha isn't in has aroha's own")
        ok(os.stat(a + "/odd/sparse").st_blocks < 100, "and the 300 MB file with a hole takes no more room than before")


def t_browse():
    a, b = fresh_homes(5)
    u = new_disk(200)
    g4("setup", u)
    g4("run")
    p = subprocess.Popen([ENGINE, "browse"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env={"PKEXEC_UID": str(A), "ASAN_OPTIONS": "detect_leaks=0"}, text=True)
    lines = []
    while (l := p.stdout.readline().strip()) not in ("end", ""):
        lines.append(l)
    path = lines[0].split(" ", 1)[1]
    s = [l.split()[1] for l in lines if l.startswith("snap ")]

    def as_a(cmd):
        return subprocess.run(["setpriv", "--reuid=%d" % A, "--regid=%d" % A, "--clear-groups", "sh", "-c", cmd], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    v = "'%s/%s/home/" % (path, s[0])
    r = as_a("cat " + v + "aroha/Documents/folder 0/file 0.txt' | sha256sum")
    ok(r.stdout.split()[0] == hashlib.sha256(open(a + "/Documents/folder 0/file 0.txt", "rb").read()).hexdigest(), "aroha can read their own backed-up file directly", r.stdout)
    ok("No such" in as_a("ls " + v + "ben'").stdout and as_a("ls " + v + "'").stdout == "aroha\n", "but there's nothing of ben's to see")
    ok("No such" in as_a("cat '%s/%s/manifest'" % (path, s[0])).stdout, "nor the list of everyone's files")
    r = as_a("echo x > " + v + "aroha/Documents/folder 0/file 0.txt'")
    ok("Read-only" in r.stdout, "nor change their own", r.stdout)
    r = subprocess.run("echo x > '%s/x'" % path, shell=True, stderr=subprocess.PIPE, text=True)
    ok(r.returncode != 0, "even root can't through it")
    st = open("/proc/%d/status" % p.pid).read()
    ok(re.search(r"Uid:\s+1000\s+1000\s+1000\s+1000", st) and re.search(r"CapEff:\s+0+\n", st) and re.search(r"Groups:\s*1000 *\n", st), "g4-backup has stopped being root", st)
    ok(g4("run").st == 0, "a backup can run meanwhile")
    p.stdin.close()
    p.wait(10)
    ok(p.returncode == 0, "it goes when its asker does")
    ok(DEV not in open("/proc/mounts").read(), "and leaves nothing mounted")


def t_kill():
    a, b = fresh_homes(150, big=25)
    u = new_disk(1200)
    g4("setup", u)
    good = {}
    cut = finished = 0
    for i in range(int(os.environ.get("G4B_KILLS", "25"))):
        for h, w in ((a, A), (b, B)):
            for _ in range(12):
                put("%s/Documents/folder %d/file %d.txt" % (h, rnd.randrange(7), rnd.randrange(150)), rnd.randbytes(rnd.randrange(90000)), w)
            put("%s/Pictures/%d.raw" % (h, rnd.randrange(25)), rnd.randbytes(3 << 20), w)
            os.chmod("%s/Pictures/%d.raw" % (h, rnd.randrange(25)), rnd.choice((0o600, 0o644, 0o666)))
        p = subprocess.Popen([ENGINE, "run"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={"ASAN_OPTIONS": "detect_leaks=0"}, start_new_session=True)
        time.sleep(rnd.random() * rnd.choice((.1, .5, 1.5, 3)))
        if rnd.random() < .5:
            os.kill(p.pid, signal.SIGKILL)
        else:
            os.killpg(p.pid, signal.SIGKILL)
        p.communicate()
        cut += p.returncode == -9
        for _ in range(100):      # (its rsync goes too: the lock says when)
            names = snaps()
            r = subprocess.run(["flock", "-n", ROOT + "/run/g4-backup/lock", "true"])
            if not r.returncode:
                break
            time.sleep(.1)
        for s in names:
            if s not in good:
                finished += 1
                with mounted():
                    good[s] = look("%s/%s/home" % (mac(), s))
                d = differ({b"aroha/" + k: v for k, v in look(a).items()} | {b"ben/" + k: v for k, v in look(b).items()}, good[s],
                           (b"", b"aroha/", b"ben/", b"aroha", b"ben", b"aroha/.cache/junk", b"ben/.cache/junk", b"aroha/.local/share/Trash/files", b"ben/.local/share/Trash/files"))
                ok(not d, "kill %d: the one that finished is whole" % i, d[:3])
    ok(cut > 5, "%d of the backups were killed, %d finished (seed %d)" % (cut, finished, seed))
    r = g4("run")
    ok(r.st == 0, "the next one finishes", r.err)
    s = snaps()[-1]
    same_as_backup(a, "aroha", s, "and is exact")
    same_as_backup(b, "ben", s, "for both")
    ok(g4("verify", "--all").st == 0, "every finished backup verifies")
    with mounted():
        for n, was in good.items():
            d = differ({k: {x: y for x, y in v.items() if x != "with"} for k, v in was.items()},
                       {k: {x: y for x, y in v.items() if x != "with"} for k, v in look("%s/%s/home" % (mac(), n)).items()})
            if d:
                ok(False, "an earlier backup changed: " + n, d[:3])
        ok(not [x for x in os.listdir(mac()) if x[0] == "."], "nothing half done is left", os.listdir(mac()))


def t_unplug():
    a, b = fresh_homes(150, big=60)
    u = new_disk(1500)
    g4("setup", u)
    ok(g4("run").st == 0, "a first backup")
    cut = 0
    for i in range(int(os.environ.get("G4B_UNPLUGS", "12"))):
        for h, w in ((a, A), (b, B)):
            for k in range(40):
                put("%s/Pictures/%d.raw" % (h, rnd.randrange(60)), rnd.randbytes(1 << 20), w)
        p = subprocess.Popen([ENGINE, "run"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={"ASAN_OPTIONS": "detect_leaks=0"})
        time.sleep(rnd.random() * rnd.choice((.3, 1, 2, 4)))
        unplug()
        t = time.time()
        try:
            err = p.communicate(timeout=60)[1].decode()
        except subprocess.TimeoutExpired:
            p.kill()
            err = "HUNG"
        if p.returncode:
            cut += 1
            if p.returncode != 5 or not re.search("unplugged|can't be opened|isn't connected", err):   # (gone before it had begun, too)
                ok(False, "unplug %d: says so" % i, (p.returncode, err))
            if state()["result"] != "unplugged":
                ok(False, "unplug %d: the state says so" % i, state())
        plug()
        r = g4("verify", "--all")
        if r.st:
            ok(False, "unplug %d: the finished backups are whole" % i, r.out + r.err)
    ok(cut > 3, "%d backups had the disk pulled out from under them; every finished one verified each time (seed %d)" % (cut, seed))
    r = g4("run")
    ok(r.st == 0, "the next one goes on", r.err)
    same_as_backup(a, "aroha", snaps()[-1], "and is exact")
    same_as_backup(b, "ben", snaps()[-1], "for both")
    ok(g4("run", "--auto").st == 0, "")
    end_disk()
    r = g4("run")
    ok(r.st == 5 and "isn't connected" in r.err, "no disk: says so", r.err)
    ok(state()["connected"] == "0" and state()["result"] == "unplugged", "and so does its state")


def t_full():
    a, b = fresh_homes(20)
    u = new_disk(260, opts=("-m", "0"))
    with mounted(False) as m:
        put(m + "/mine.bin", rnd.randbytes(5 << 20))
        mine = look(m + "/mine.bin")
    g4("setup", u)
    seen = []
    for i in range(8):
        for k in range(4):
            put("%s/Pictures/%d.raw" % (a, k), rnd.randbytes(10 << 20))
        r = g4("run")
        now = snaps()
        if r.st:
            ok(False, "backup %d on a small disk" % i, r.err)
        gone = [s for s in seen if s not in now]
        if gone and gone != seen[:len(gone)]:
            ok(False, "the oldest go first", (seen, now))
        seen = now
    ok(len(seen) < 8 and int(seen[0][:6]) > 1, "8 backups of 40 MB on a 260 MB disk: the oldest went, %d are kept" % len(seen), seen)
    same_as_backup(a, "aroha", seen[-1], "the newest is exact")
    ok(g4("verify", "--all").st == 0, "all that are left verify")
    with mounted() as m:
        ok(look(m + "/mine.bin") == mine, "someone's own file on the disk is still there")
    # one that can never fit: nothing deleted for it
    for k in range(4):
        put("%s/Pictures/huge%d" % (a, k), rnd.randbytes(80 << 20))
    r = g4("run")
    ok(r.st == 8 and "too small" in r.err and snaps() == seen, "one that can't fit deletes nothing, and says how much is missing", (r.err, snaps()))
    ok(state()["result"] == "full" and g4("run", "--auto").st == 0 and snaps() == seen, "and doesn't try again every hour")
    with mounted():
        ok(not [x for x in os.listdir(mac()) if x[0] == "."], "the part of it that was copied is cleared away")
    for k in range(4):
        os.unlink("%s/Pictures/huge%d" % (a, k))
    # only one backup, and the next doesn't fit beside it
    new_disk(150, opts=("-m", "0"))
    fresh_homes(5)
    g4("setup", uuid())
    for k in range(8):
        put("%s/Pictures/%d.raw" % (a, k), rnd.randbytes(10 << 20))
    ok(g4("run").st == 0, "one backup that fills most of a disk")
    only = snaps()
    for k in range(8):
        put("%s/Pictures/%d.raw" % (a, k), rnd.randbytes(10 << 20))
    r = g4("run")
    ok(r.st == 8 and snaps() == only and g4("verify").st == 0, "the only backup is never deleted for a new one", (r.st, r.err))


def t_problems():
    a, b = fresh_homes(20)
    u = new_disk(300, opts=("-m", "0"))
    g4("setup", u)
    g4("run")
    clean = snaps()[-1]
    # far fewer files: noted, and the last good one is protected
    for i in range(150):
        put("%s/Many/%d" % (a, i), b"x%d" % i)
    g4("run")
    clean = snaps()[-1]
    shutil.rmtree(a + "/Many")
    shutil.rmtree(a + "/Documents")
    g4("run")
    ok(state()["problems"] == "1" and "far fewer" in g4("problems").out, "most of the files gone: it says so", g4("problems").out)
    for i in range(6):
        for k in range(5):
            put("%s/Pictures/%d.raw" % (a, k), rnd.randbytes(11 << 20))
        # keep each one "with problems", by its info: as a dying disk's would be
        r = g4("run")
        with mounted(False):
            p = "%s/%s/info" % (mac(), snaps()[-1])
            t = open(p).read().replace("problems=0", "problems=3")
            open(p, "w").write(t)
        if r.st:
            ok(False, "run %d" % i, r.err)
    ok(clean in snaps() and len(snaps()) < 8, "with the disk full, the newest backup without problems outlives newer ones with them", (clean, snaps()))


def flip(path, at):
    s = os.stat(path)
    with open(path, "r+b") as f:
        f.seek(at)
        c = f.read(1)
        f.seek(at)
        f.write(bytes([c[0] ^ 4]))
    os.utime(path, ns=(s.st_atime_ns, s.st_mtime_ns))


def t_damage():
    a, b = fresh_homes(30)
    put(a + "/thesis.doc", rnd.randbytes(3 << 20))
    u = new_disk(300)
    g4("setup", u)
    g4("run")
    s = snaps()[-1]
    with mounted(False):
        flip("%s/%s/home/aroha/thesis.doc" % (mac(), s), 2000001)
        os.unlink("%s/%s/home/ben/Documents/folder 2/file 2.txt" % (mac(), s))
        # (one is truncated)
        os.truncate("%s/%s/home/ben/Documents/folder 3/file 3.txt" % (mac(), s), 3)
    r = g4("verify")
    ok(r.st == 7 and "home/aroha/thesis.doc" in r.out and "file 2.txt" in r.out and "file 3.txt" in r.out and r.out.count("\ndamaged") + r.out.startswith("damaged") == 3,
       "one bit turned, one file gone, one cut short: verify finds exactly those", r.out)
    ok(state()["damaged"] == "3" and state()["damaged-backups"] == "1", "and the state says so")
    r = g4("restore", s, "thesis.doc", "--keep-both", uid=A)
    ok(r.st == 7 and "damaged thesis.doc" in r.out and not [n for n in os.listdir(a) if "from" in n], "a damaged file isn't restored as if it were good", r.err)
    r = g4("restore", s, "thesis.doc", "--keep-both", "--anyway", uid=A)
    ok(r.st == 0, "unless that's asked for", (r.st, r.err))
    os.unlink([a + "/" + n for n in os.listdir(a) if "from" in n][0])
    r = g4("run")
    ok(r.st == 0, "the next backup", r.err)
    same_as_backup(a, "aroha", snaps()[-1], "copies the damaged file afresh instead of linking to it")
    same_as_backup(b, "ben", snaps()[-1], "and the lost ones")
    ok(g4("verify").st == 0, "and verifies")
    # the lists themselves
    s = snaps()[-1]
    with mounted(False):
        p = "%s/%s/manifest" % (mac(), s)
        t = open(p, "rb").read()
        open(p, "wb").write(t[:len(t) // 2])
    ok(g4("verify").st == 7, "a manifest cut short is noticed")
    r = g4("run")
    ok(r.st == 0 and g4("verify").st == 0, "and the next backup gets over it", r.err)
    s = snaps()[-1]
    with mounted(False):
        flip("%s/%s/manifest" % (mac(), s), 40)
    ok(g4("verify").st == 7, "a manifest with one bit turned is noticed")
    ok(g4("run").st == 0, "")
    same_as_backup(a, "aroha", snaps()[-1], "still exact after it")


def t_readonly():
    a, b = fresh_homes(5)
    u = new_disk(100)
    g4("setup", u)
    g4("run")
    s = snaps()
    before = hashlib.sha256(open(IMG, "rb").read()).digest()
    end = sh("dmsetup", "suspend", DM)
    sh("dmsetup", "load", DM, "--readonly", "--table", table("linear"))
    sh("dmsetup", "resume", DM)
    r = g4("run")
    ok(r.st == 1 and "locked" in r.err, "a locked disk: says so", (r.st, r.err))
    ok(snaps() == s, "its backups can still be listed")
    ok(g4("verify").st == 0, "and verified")
    os.unlink(a + "/Documents/folder 0/file 0.txt")
    ok(g4("restore", s[0], "Documents/folder 0/file 0.txt", uid=A).st == 0, "and restored from")
    ok(g4("setup", u).st == 1, "it can't be chosen")
    ok(hashlib.sha256(open(IMG, "rb").read()).digest() == before, "and not a byte of it changed")
    # mounted read-only by the desktop at the same time
    plug()
    with mounted():
        r = g4("run")
        ok(r.st == 1 and "locked" in r.err, "mounted read-only elsewhere: says so", r.err)
    with mounted(False):
        ok(g4("run").st == 0, "mounted by the desktop as usual: backs up")
    # pulled out after it was found and before it's mounted: what's in memory can still be mounted, but only to read
    with mounted():
        p = subprocess.Popen(["strace", "-f", "-qq", "-o", "/dev/null", "-e", "inject=mount:delay_enter=8000000:when=1", ENGINE, "run"],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env={"ASAN_OPTIONS": "detect_leaks=0"})
        time.sleep(4)
        unplug()
        err = p.communicate()[1]
        ok(p.returncode == 5 and "isn't connected" in err and state()["result"] == "unplugged", "pulled out just before it's mounted: that's what is said, not that it's locked", (p.returncode, err))
    plug()


def t_coarse():
    a, b = fresh_homes(10)
    u = new_disk(200, opts=("-I", "128"))
    g4("setup", u)
    ok(g4("run").st == 0 and g4("run").st == 0, "a disk that keeps whole seconds only")
    ok(int(state()["new-bytes"]) == 0, "still copies nothing twice", state()["new-bytes"])
    with mounted():
        x = look(a)
        y = look("%s/%s/home/aroha" % (mac(), snaps()[-1]))
        for v in list(x.values()) + list(y.values()):
            v["mtime"] //= 10 ** 9
        d = differ(x, y, SKIP)
        ok(not d, "and is exact but for that", d[:3])
    r = g4("restore", snaps()[-1], ".", "--merge", uid=A)
    ok(r.st == 0 and not [x for x in os.listdir(a) if x.startswith("Before")], "putting back a home folder nothing has changed in replaces nothing", r.out)
    p = a + "/Documents/folder 1/file 1.txt"
    t = os.stat(p).st_mtime_ns // 10 ** 9 * 10 ** 9
    old = open(p, "rb").read()
    put(p, bytes(c ^ 1 for c in old), A, 0o640, t + 5000)
    r = g4("restore", snaps()[-1], ".", "--merge", uid=A)
    ok(r.st == 0 and open(p, "rb").read() == old and "aside" in r.out, "but one changed within the same second is put back", (r.st, r.err))


def t_whichdisk():
    """What the list says of a disk, and which disk it is, are of the same one"""
    if SHUT:
        print("NOT TESTED: what udev says of another disk (it can't be told anything from in here: start backup-engine.sh whichdisk by itself for that)")
        return
    fresh_homes(1)
    new_disk(100, opts=("-L", "SECOND"))
    end_disk()
    os.rename(IMG, IMG + ".second")
    new_disk(100, opts=("-L", "FIRST"))
    node = os.path.realpath(DEV)
    rec = "/run/udev/data/b%s" % open("/sys/class/block/%s/dev" % os.path.basename(node)).read().strip()

    def entry(out):
        for b in out.split("\n\n"):
            e = dict(l.split("=", 1) for l in b.strip().split("\n") if "=" in l)
            if e.get("device") == node:
                return e

    def seq():
        return open("/sys/class/block/%s/diskseq" % os.path.basename(node)).read().strip()

    e = entry(g4("disks").out)
    ok(e and e["label"] == "FIRST" and e.get("ident", "").startswith(seq() + ":104857600:"), "a disk is listed with which one it is", (e, seq()))
    # udev's record is still of the one before (this test's own device's record, and put back)
    was = open(rec).read()
    try:
        with open(rec, "w") as f:
            f.write(was.replace("by-diskseq/" + seq(), "by-diskseq/1"))
        ok(entry(g4("disks").out) is None, "a name that's another disk's isn't shown", rec)
    finally:
        with open(rec, "w") as f:
            f.write(was)
    ok(entry(g4("disks").out) is not None, "and once it's its own, it is")
    # changed for another while the list is being made
    p = subprocess.Popen(["strace", "-qq", "-o", "/dev/null", "-P", rec, "-e", "trace=openat", "-e", "inject=openat:delay_exit=6000000:when=1", ENGINE, "disks"],
                         stdout=subprocess.PIPE, text=True, env={"ASAN_OPTIONS": "detect_leaks=0"})
    time.sleep(3)
    old = seq()
    os.rename(IMG, IMG + ".first")
    os.rename(IMG + ".second", IMG)
    plug()
    out = p.communicate()[0]
    if os.path.realpath(DEV) != node:
        print("SKIP  the second disk got another name (another test's disk came or went)")
        return
    e = entry(out)
    ok(os.path.realpath(DEV) == node and seq() != old, "(another disk has its name now)", (os.path.realpath(DEV), node, seq(), old))
    ok(not e or (e["label"] == "SECOND" and e.get("ident", "").startswith(seq() + ":")), "one changed while it was read: never the old one's name with the new one's identity", e)
    ok((entry(g4("disks").out) or {}).get("label") == "SECOND", "and then it's the new one")


def t_clock():
    a, b = fresh_homes(5)
    u = new_disk(200)
    g4("setup", u)
    g4("run")
    n1 = snaps()
    ok(g4("run", "--auto").st == 0 and snaps() == n1, "not due yet: --auto does nothing")
    clock(-50 * 365 * 86400)
    put(a + "/Documents/then", b"1976")
    ok(g4("run", "--auto").st == 0 and len(snaps()) == 2, "the clock has gone back 50 years: it backs up")
    ok(snaps()[0] == n1[0] and snaps()[1][7:11] < "1980" and snaps()[1] > snaps()[0], "and it still comes after", snaps())
    same_as_backup(a, "aroha", snaps()[-1], "exactly")
    ok(g4("run", "--auto").st == 0 and len(snaps()) == 2, "and only once")
    clock(-100 * 365 * 86400)
    ok(g4("run").st == 0 and len(snaps()) == 3, "a clock before 1970", snaps())
    clock(0)
    ok(g4("run", "--auto").st == 0 and len(snaps()) == 4, "the clock put right: due again")
    clock(21 * 3600)
    ok(g4("run", "--auto").st == 0 and len(snaps()) == 5, "a day later: due")
    clock(31 * 86400 + 21 * 3600)
    with mounted(False):
        flip("%s/%s/home/aroha/Documents/folder 0/file 0.txt" % (mac(), snaps()[-1]), 0)
    g4("run", "--auto")
    ok(state()["damaged"] == "1", "once a month all of the newest one is read, and damage found", state())
    g4("set", "every=manual")
    clock(400 * 86400)
    n = len(snaps())
    ok(g4("run", "--auto").st == 0 and len(snaps()) == n, "every=manual: never by itself")


def t_power():
    a, b = fresh_homes(30, big=300)      # (large enough that it isn't through before it's looked at)
    u = new_disk(1500)
    g4("setup", u)
    power(False)
    ok(g4("run", "--auto").st == 0 and not snaps(), "on battery it doesn't start by itself")
    power(True)
    p = subprocess.Popen([ENGINE, "run", "--auto"], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    time.sleep(.3)
    power(False)
    st = {}
    for _ in range(100):
        time.sleep(.1)
        st = state()
        if st.get("now-state") == "paused" or p.poll() is not None:
            break
    if not ok(st.get("now-state") == "paused", "the adapter unplugged during one: it pauses", st):
        return
    time.sleep(1)
    kids = sh("pgrep", "-P", str(p.pid), check=False).split()
    ok(kids == [] or all(open("/proc/%s/stat" % k).read().rsplit(")", 1)[1].split()[0] in "TZ" for k in kids), "with rsync stopped")
    power(True)
    e = p.communicate(timeout=120)[1]
    ok(p.returncode == 0 and len(snaps()) == 1, "and goes on once it's back", (p.returncode, e[-3000:]))
    same_as_backup(a, "aroha", snaps()[-1], "exactly")
    # stop
    for k in range(150):
        put("%s/Pictures/%d.raw" % (a, k), rnd.randbytes(1 << 20))
    p = subprocess.Popen([ENGINE, "run"], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    for _ in range(600):                 # (on a busy machine it can take a while to say that it's there)
        if state().get("now-state"):
            break
        time.sleep(.05)
    ok(g4("run").st == 4, "one at a time")
    ok(g4("stop").st == 0, "stop")
    e = p.communicate(timeout=30)[1]
    ok(p.returncode == 3 and len(snaps()) == 1 and state()["result"] == "stopped", "stops it, with nothing half done to be seen", (p.returncode, e[-3000:]))
    ok(g4("stop").st == 1, "nothing to stop: says so")
    ok(g4("run").st == 0, "the next goes on")
    same_as_backup(a, "aroha", snaps()[-1], "exactly")


def t_newmac():
    a, b = fresh_homes(30)
    odd_things(a)
    os.mknod(a + "/device", stat.S_IFBLK | 0o666, os.makedev(8, 0))
    os.chown(a + "/device", A, A)
    os.setxattr(a + "/odd/suid", "security.capability", bytes.fromhex("0100000200040000000000000000000000000000"))
    u = new_disk(700)
    g4("setup", u)
    ok(g4("run").st == 0, "the old Mac's backup")
    orig = look(a)
    # a clean install: same Mac, no settings, a new account with another number
    shutil.rmtree(ROOT + "/etc/g4linux")
    shutil.rmtree(ROOT + "/var/lib/g4linux")
    new = HOMES + "/arohan"
    os.makedirs(new)
    put(new + "/.bashrc", b"skel", 1005)
    os.chown(new, 1005, 1005)
    with open(ROOT + "/etc/passwd", "a") as f:
        f.write("arohan:x:1005:1005::%s:/bin/bash\n" % new)
    put(ROOT + "/etc/skel/.bashrc", b"skel", 0)
    os.makedirs(ROOT + "/home", exist_ok=True)
    e = scan()
    ok(len(e) == 2 and e[0]["kind"] == "backup" and {x["login"]: x["name"] for x in e} == {"aroha": "Aroha Ngata", "ben": "Ben"}, "scan says whose backups are on it", e)
    folder = e[0]["mac"]
    back = ("backup", u, folder, "latest", "aroha")
    r = g4("import", "--measure", *back, "-")
    ok(r.st == 0 and int(re.search(r"need (\d+)", r.out).group(1)) > 100000, "how much there is, before there's an account", r.out + r.err)
    r = g4("import", *back, "arohan")
    ok(r.st == 0 and "imported" in r.out, "a home folder into the new account", (r.st, r.out[-300:], r.err))
    got = look(new)
    for v in orig.values():
        v["uid"] = v["gid"] = 1005
        v["mode"] &= ~0 if stat.S_ISLNK(v["mode"]) else ~0o6002   # (nobody else's to write to, and no set-user-ID)
        v["xattr"].pop("security.capability", None)
        v["xattr"].pop("system.posix_acl_access", None)     # (people named in one are other people here)
    for v in got.values():
        v["xattr"].pop("system.posix_acl_access", None)
    gone = [k for k in orig if k.startswith((b".cache", b".local/share/Trash", b".thumbnails"))]
    d = differ(orig, got, SKIP + (b"", b".", b".bashrc", b"device", b"odd/fifo", b"odd/s") + tuple(gone))
    ok(not d, "everything in it, exactly, and all the new account's", d[:4])
    ok(not os.path.lexists(new + "/device"), "a device file on somebody's disk isn't made here")
    ok("security.capability" not in os.listxattr(new + "/odd/suid"), "nor a program's special powers")
    ok(g4("import", *back, "arohan").st == 6, "a second time, the home folder has files in it: left alone")
    ok(g4("import", *back, "root").st == 1, "never into root's")
    ok(g4("import", "backup", u, "..", "latest", "aroha", "arohan").st == 2 and g4("import", "backup", u, folder, "latest", "../x", "arohan").st == 2 and
       g4("import", "copy", u, "../x", "arohan").st == 2, "odd names refused")
    r = g4("setup", u)
    ok(r.st == 0 and r.out == "found %s\n" % folder, "choosing the disk again finds this Mac's backups", r.out)
    ok(g4("run").st == 0 and len(snaps()) == 2, "and carries on after them")
    put(ROOT + "/etc/machine-id", b"another mac\n", 0)
    r = g4("setup", u)
    ok(r.out.startswith("new "), "another Mac gets a folder of its own", r.out)
    g4("run")
    with mounted() as m:
        ok(len(os.listdir(m + "/G4 Linux Backups")) == 3, "beside the first")


def scan():
    r = g4("scan")
    out = []
    for block in r.out.split("\n\n")[1:]:
        e = dict(l.split("=", 1) for l in block.strip().split("\n"))
        # (other people's test disks are here too)
        if e["disk"].lower() == uuid().lower():
            out.append(e)
    return out


def account(login, uid, skel=True):
    home = HOMES + "/" + login
    if os.path.ismount(home):
        sh("umount", home)
    shutil.rmtree(home, ignore_errors=True)
    os.makedirs(home + "/Desktop")
    os.makedirs(ROOT + "/etc/skel/.config/gtk-3.0", exist_ok=True)
    put(ROOT + "/etc/skel/.bash_profile", b"# this system's own\n", 0)
    put(ROOT + "/etc/skel/.config/gtk-3.0/settings.ini", b"[Settings]\n", 0)
    if skel:
        shutil.copytree(ROOT + "/etc/skel", home, dirs_exist_ok=True)
    os.makedirs(home + "/.config/g4linux", exist_ok=True)
    put(home + "/.config/g4linux/setup-user", b"# marker\n")
    sh("chown", "-R", "%d:%d" % (uid, uid), home)
    os.chmod(home, 0o750)
    lines = [l for l in open(ROOT + "/etc/passwd") if not l.startswith(login + ":")]
    with open(ROOT + "/etc/passwd", "w") as f:
        f.writelines(lines + ["%s:x:%d:%d::%s:/bin/bash\n" % (login, uid, uid, home)])
    return home


OLD = {"Documents/Letters/Mere.txt": b"Kia ora\n", "Documents/caf\u00e9 \u2013 menu.txt": b"flat white\n", "Pictures/a.jpg": None, "Music/w.mp3": None,
       "Desktop/note": b"", ".config/g4linux/dock.conf": b"file=/home/hana/Documents\n", ".ssh/id_ed25519": b"secret\n", ".mozilla/x": b"y",
       ".bash_profile": b"exec startx\n", ".xinitrc": b"exec wmaker\n", ".config/windowmaker/Defaults/WindowMaker": b"{}",
       ".config/autostart/x.desktop": b"[Desktop Entry]\nExec=evil\n", ".cache/big": b"c" * 5000, "Documents/.DS_Store": b"m", "Documents/._.DS_Store": b"m",
       "Fonts/Garamond": b"", "Fonts/._Garamond": b"\0\5\x16\7\0\2\0\0" + b"\0" * 16 + b"FFILDMOV" * 600}      # (all there is of an old Mac's font)
NOT = (".bash_profile", ".xinitrc", ".config/windowmaker", ".config/autostart", ".cache", "Documents/.DS_Store", "Documents/._.DS_Store")


def old_home(at):
    want = {}
    for rel, data in OLD.items():
        data = rnd.randbytes(300000 + rnd.randrange(1000)) if data is None else data
        os.makedirs(os.path.dirname(at + "/" + rel), exist_ok=True)
        with open(at + "/" + rel, "wb") as f:
            f.write(data)
        if not rel.startswith(NOT):
            want[rel] = data
    return want


def check_copy(home, want, uid, what):
    bad = []
    for rel, data in want.items():
        p = home + "/" + rel
        if rel.endswith("dock.conf"):
            data = data.replace(b"/home/hana/", home.encode() + b"/")
        if not os.path.isfile(p) or open(p, "rb").read() != data or os.stat(p).st_uid != uid:
            bad.append(rel)
    ok(not bad, what, bad)
    ok(open(home + "/.bash_profile").read() == "# this system's own\n" and not any(os.path.lexists(home + "/" + n) for n in NOT[1:]),
       "but not how the old system's desktop started, nor caches")
    ok(stat.S_IMODE(os.stat(home).st_mode) == 0o750, "the home folder's own permissions are as they were")


def t_bring():
    """A home folder dragged onto a disk by hand"""
    fresh_homes(2)
    for fs in ("vfat", "exfat", "hfsplus", "ext4"):
        if not (shutil.which("mkfs." + fs) or (fs == "hfsplus" and HFS[0] and os.path.exists(HFS[-1]))):
            print("SKIP  no mkfs." + fs)
            continue
        u = new_disk(300, fs=fs)
        os.makedirs(MNT, exist_ok=True)
        r = subprocess.run(["mount", DEV, MNT], stderr=subprocess.PIPE, text=True)
        if r.returncode:
            print("SKIP  this kernel can't mount " + fs, r.stderr.strip())
            continue
        os.makedirs(MNT + "/Old Mac")
        want = old_home(MNT + "/Old Mac/hana")
        os.makedirs(MNT + "/Photos/Pictures")
        sh("umount", MNT)
        before = sh("sha256sum", IMG)
        home = account("hemi", 1007)
        e = scan()
        ok(len(e) == 1 and e[0]["kind"] == "copy" and e[0]["path"] == "Old Mac/hana" and e[0]["login"] == "hana", fs + ": found, and nothing else is", e)
        r = g4("import", "copy", u, "Old Mac/hana", "hemi")
        ok(r.st == 0 and "lost 0" in r.out, fs + ": brought", (r.st, r.out[-300:], r.err))
        ok(("\nunseen\n" in r.out) == (fs == "hfsplus"), fs + ": and it's said if a file's hidden part can't be seen there", r.out[-300:])
        check_copy(home, want, 1007, fs + ": byte for byte, for an account of another name")
        ok(fs in ("hfsplus", "ext4") or stat.S_IMODE(os.stat(home + "/.ssh/id_ed25519").st_mode) == 0o600, fs + ": and private")
        ok(sh("sha256sum", IMG) == before, fs + ": nothing on the disk changed")
        ok(g4("import", "copy", u, "Old Mac/hana", "hemi").st == 6, fs + ": not a second time")
        ok(b"lost" not in open(home + "/.config/g4linux/setup-user", "rb").read() and not g4("import", "copy", u, "Photos/none", "hemi").st == 0, fs + ": a folder that isn't there: says so")


def t_hostile():
    """A disk made to do harm, and accounts that aren't new"""
    fresh_homes(2)
    u = new_disk(200)
    os.makedirs(MNT, exist_ok=True)
    sh("mount", DEV, MNT)
    h = MNT + "/home/hana"
    old_home(h)
    canary = T + "/canary"
    shutil.rmtree(canary, ignore_errors=True)
    os.makedirs(canary)
    put(canary + "/f", b"untouched", 0)
    shutil.rmtree(h + "/.config")
    os.symlink(canary, h + "/.config")                 # where root would next write
    os.symlink("/etc/shadow", h + "/Documents/shadow")
    os.symlink(canary, h + "/Desktop/link")
    os.symlink(h, MNT + "/home/link")                  # a home folder that's a link
    shutil.copy("/bin/true", h + "/suid")
    os.chown(h + "/suid", 0, 0)
    os.chmod(h + "/suid", 0o6777)
    os.mknod(h + "/disk", stat.S_IFBLK | 0o666, os.makedev(8, 0))
    os.mkfifo(h + "/Documents/fifo")
    os.chmod(h, 0o777)
    put(h + "/a\nmac=x", b"odd", 0)
    os.makedirs(MNT + "/x\n\nkind=backup/hemi/Documents")
    os.makedirs(MNT + "/x\n\nkind=backup/hemi/Pictures")
    os.makedirs(MNT + "/G4 Linux Backups/EVIL/home/x")   # not made by root's g4-backup
    os.chown(MNT + "/G4 Linux Backups", 1001, 1001)
    sh("umount", MNT)
    home = account("hemi", 1007)
    e = scan()
    ok({x["path"] for x in e} == {"home/hana", "x\\012\\012kind=backup/hemi"} and all(x["kind"] == "copy" for x in e), "names can't forge an entry, a link isn't a home, a folder that isn't ours isn't a backup", e)
    was = look(canary)
    r = g4("import", "copy", u, "home/hana", "hemi")
    ok(r.st in (0, 7) and "imported" in r.out, "it's brought", (r.st, r.out[-300:], r.err[-300:]))
    ok(not differ(was, look(canary)), "nothing written through its links", os.listdir(canary))
    ok(os.path.isfile(home + "/.config/g4linux/setup-user") or os.path.islink(home + "/.config"), "the settings folder")
    ok(os.path.islink(home + "/Documents/shadow"), "a link is only a link")
    st = os.stat(home + "/suid")
    ok(not st.st_mode & 0o6002 and st.st_uid == 1007, "no set-user-ID program", oct(st.st_mode))
    ok(not os.path.lexists(home + "/disk") and not os.path.lexists(home + "/Documents/fifo"), "no device or pipe")
    ok(stat.S_IMODE(os.stat(home).st_mode) == 0o750, "the home folder isn't opened to everyone")
    ok(g4("import", "copy", u, "home/link", "hemi").st == 1, "a link in the way is refused")
    r = g4("import", "backup", u, "somemac-12345678", "latest", "aroha", "hemi")
    ok(r.st == 1 and "isn't one g4-backup made" in r.err and "connected" not in r.err, "that folder isn't ours, and that's what's said, not that the disk has gone", (r.st, r.err))
    # accounts in use
    for n, (rel, data) in enumerate((("Documents/mine.txt", b"mine"), (".bash_profile", b"changed\n"), (".bash_history", b"ls\n"))):
        home = account("hemi", 1007)
        put(home + "/" + rel, data, 1007)
        before = look(home)
        r = g4("import", "copy", u, "home/hana", "hemi")
        ok(r.st == 6 and rel in r.err and not differ(before, look(home)), "an account with %s of its own is left alone" % rel, r.err)


def t_little():
    """Too little space, the disk pulled out, and going on after"""
    fresh_homes(2)
    u = new_disk(400)
    os.makedirs(MNT, exist_ok=True)
    sh("mount", DEV, MNT)
    want = old_home(MNT + "/hana")
    for i in range(60):
        want["Pictures/%d.raw" % i] = rnd.randbytes(1 << 20)
        with open(MNT + "/hana/Pictures/%d.raw" % i, "wb") as f:
            f.write(want["Pictures/%d.raw" % i])
    with open(MNT + "/hana/sparse", "wb") as f:
        f.truncate(2 << 30)
    sh("umount", MNT)
    home = account("hemi", 1007)
    sh("mount", "-t", "tmpfs", "-o", "size=30m,uid=1007,gid=1007,mode=750", "tmpfs", home)
    shutil.copytree(ROOT + "/etc/skel", home, dirs_exist_ok=True)
    before = look(home)
    r = g4("import", "copy", u, "hana", "hemi")
    ok(r.st == 8 and not differ(before, look(home)), "too little space is known before anything's copied", (r.st, r.out, r.err))
    ok(g4("import", "--measure", "copy", u, "hana", "hemi").st == 8, "--measure says so too")
    sh("umount", home)
    home = account("hemi", 1007)
    r = g4("import", "--measure", "copy", u, "hana", "hemi")
    ok(r.st == 0 and int(re.search(r"need (\d+)", r.out).group(1)) < 100 << 20, "a file that's mostly a hole counts for what it holds", r.out)
    put(ROOT + "/etc/g4linux/setup-pending", b"", 0)
    env = {"ASAN_OPTIONS": "detect_leaks=0"}
    cut = 0
    for i in range(6):
        p = subprocess.Popen([ENGINE, "import", "copy", u, "hana", "hemi"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
        time.sleep(.05 + rnd.random() * .5)
        if i % 2:
            unplug()                            # (its hole can still be read, and that's 2 GB of zeros on a busy machine)
            p.communicate(timeout=600)
            cut += p.returncode == 5
            plug()
            settle()
        else:
            p.send_signal(signal.SIGTERM if i % 4 else signal.SIGKILL)
            p.communicate(timeout=600)
        if p.returncode == 0:
            break
    ok(p.returncode != 0 or i, "pulled out and killed, %d times (%d said the disk had gone)" % (i + 1, cut))
    if p.returncode:
        other = account("ana", 1008)
        put(other + "/Documents/mine.txt", b"mine", 1008)
        ok(g4("import", "copy", u, "hana", "ana").st == 6, "one that was cut short is no way into another account that has files")
        r = g4("import", "copy", u, "hana", "hemi")
        ok(r.st == 0, "while the Mac's being set up, it goes on from there", (r.st, r.out[-300:], r.err))
    check_copy(home, want, 1007, "and ends with all of it")
    ok(not [n for d, _, f in os.walk(home) for n in f if re.search(r"\.\w+\.\w{6}$", n)], "no half files left")
    ok(g4("import", "copy", u, "hana", "hemi").st == 6, "and then never again")


def t_byteorder():
    """A backup made on a G4 read on this machine, and the reverse (G4B_OTHER: the engine of the other byte order, or, with
    G4B_OLDER=1, an older version's)"""
    global ENGINE
    other, mine = os.environ.get("G4B_OTHER"), ENGINE
    if not other:
        print("SKIP  no engine of the other byte order (G4B_OTHER)")
        return
    os.makedirs(ROOT, exist_ok=True)
    for first, second, way in ((mine, other, "this engine's, read by the other"), (other, mine, "the other's, read by this one")):
        ENGINE = first
        a, b = fresh_homes(80)
        odd_things(a)
        os.chown(a + "/odd/sub", A, A)
        os.chown(a + "/odd/root's", A, A)
        os.makedirs(ROOT + "/home", exist_ok=True)
        put(ROOT + "/etc/skel/.bashrc", b"skel", 0)
        u = new_disk(900)
        g4("setup", u)
        ok(g4("run").st == 0, way + ": made")
        put(a + "/Documents/new.txt", b"second day")
        ok(g4("run").st == 0, "and another")
        ENGINE = second
        r = g4("verify", "--all")
        ok(r.st == 0, "both are found good", (r.st, r.out[-300:], r.err[-300:]))
        n = snaps()[0]
        r = g4("restore", n, "odd", "--to", HOMES, "--user", "aroha")
        ok(r.st in (0, 1), "restore", r.err)
        e = scan()
        home = account("hemi", 1007, skel=False)
        r = g4("import", "backup", u, e[0]["mac"], "latest", "aroha", "hemi")
        ok(r.st == 0 and open(home + "/Documents/new.txt").read() == "second day", "a home folder out of it, checked against its list", (r.st, r.out[-300:], r.err))
        shutil.rmtree(home)             # (or the next backup would have a third home folder to copy)
        lines = [l for l in open(ROOT + "/etc/passwd") if not l.startswith("hemi:")]
        with open(ROOT + "/etc/passwd", "w") as f:
            f.writelines(lines)
        shutil.rmtree(a + "/Documents")
        r = g4("restore", n, ".", "--merge", "--user", "aroha")
        ok(r.st == 0, "the whole home folder put back", (r.st, r.err[-600:]))
        if second == other and os.environ.get("G4B_OLDER"):     # (the first version put it back as it was)
            print("  .. a program that ran as its owner, put back by the older version:", oct(os.stat(a + "/odd/suid").st_mode))
        else:
            ok(stat.S_IMODE(os.stat(a + "/odd/suid").st_mode) == 0o755, "but no program that runs as its owner")
        os.chmod(a + "/odd/suid", 0o4755)
        same_as_backup(a, "aroha", n, "exactly", SKIP + (b"Documents/new.txt",) + tuple(k for k in look(a) if k.startswith(b"Before")))
        put(a + "/Documents/third.txt", b"third")
        r = g4("run")
        ok(r.st == 0 and len(snaps()) == 3, "and it carries on with the next", r.err)
        ok(int(state()["new-bytes"]) < 1 << 20, "copying only what's new", state()["new-bytes"])
        ENGINE = first
        ok(g4("verify", "--all").st == 0, "which the first finds good")
    ENGINE = mine


def t_health():
    fresh_homes(3)
    u = new_disk(100)
    g4("setup", u)
    g4("run")
    ok(state()["mac-disk"] == "unknown", "no word on the Mac's disk: unknown", state())
    disk = os.path.basename(os.path.realpath("/sys/class/block/" + os.path.basename(sh("findmnt", "-no", "SOURCE", "/").strip()) + "/.."))
    os.makedirs(ROOT + "/dev", exist_ok=True)
    put(ROOT + "/dev/kmsg", b"3,1,1,-;blk_update_request: I/O error, dev %s, sector 5\n3,2,2,-;I/O error, dev sdzz, sector 5\n" % disk.encode(), 0)
    g4("run")
    ok(state()["mac-disk"] == "errors" and state()["mac-disk-why"].startswith("1 read"), "the kernel's errors for this disk are noticed, another's aren't", state())
    os.makedirs(ROOT + "/usr/sbin", exist_ok=True)

    def smart(out, st):
        put(ROOT + "/usr/sbin/smartctl", ("#!/bin/sh\ncat <<'E'\n%s\nE\nexit %d\n" % (out, st)).encode(), 0, 0o755)
        g4("run")
        return state()
    os.unlink(ROOT + "/dev/kmsg")
    row = "%3d %s 0x0012 100 100 000 Old_age Always - %d"
    ok(smart("PASSED\n" + row % (197, "Current_Pending_Sector", 0), 0)["mac-disk"] == "ok", "SMART: healthy")
    ok(smart("PASSED\n" + row % (197, "Current_Pending_Sector", 12), 0)["mac-disk-why"].startswith("12 parts"), "SMART: parts that can't be read", state())
    ok(smart("FAILED!", 8)["mac-disk"] == "failing", "SMART: failing")
    ok(smart("no such device", 2)["mac-disk"] == "unknown", "SMART: can't say")


# ---- what an independent review found: each of these failed first ----
def racer(kind, *a, uid=B):
    """This file again, as BEN: swaps things under root's hands (see race below)"""
    p = subprocess.Popen(["setpriv", "--reuid=%d" % uid, "--regid=%d" % uid, "--clear-groups", sys.executable, os.path.abspath(__file__), "--race", kind, *a],
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=dict(os.environ))
    p.stdout.readline()
    return p


def race(kind, *a):
    import ctypes
    c = ctypes.CDLL(None, use_errno=True)
    if kind == "exchange":         # a link in place of .try-N, the moment it's made
        m, target = a[:2]          # (a third: only when all of it's been copied and checked)
        os.symlink(target, m + "/l")
        n = 1 + max([int(x[5:]) for x in os.listdir(m) if x.startswith(".try-")] + [0])
        t, l = b"%s/.try-%06d" % (os.fsencode(m), n), os.fsencode(m + "/l")
        print("ready", flush=True)
        end = time.time() + 5
        while time.time() < end:
            if (len(a) < 3 or os.path.exists(os.fsdecode(t) + "/info")) and not c.renameat2(-100, l, -100, t, 2):
                print("swapped", flush=True)
                break
    elif kind == "flip":           # a folder of his own, and a link in its place, over and over
        at, target, secs = a
        os.path.islink(at + "/l") and os.unlink(at + "/l")
        os.path.lexists(at + "/l") or os.symlink(target, at + "/l")
        x, y = os.fsencode(at + "/d"), os.fsencode(at + "/l")
        print("ready", flush=True)
        end = time.time() + float(secs)
        while time.time() < end:
            c.renameat2(-100, x, -100, y, 2)
            time.sleep(.0005)
    elif kind == "rewrite":        # a file written over, in place, as soon as somebody reads it: once, or until told to stop
        path, blocks, often = a[0], int(a[1]), a[2] == "always"
        i = c.inotify_init()
        c.inotify_add_watch(i, os.fsencode(path), 1)
        f, gen = os.open(path, os.O_WRONLY), 1
        print("ready", flush=True)
        end = time.time() + 120
        while time.time() < end and (gen == 1 or often):
            if gen == 1:
                os.read(i, 4096)
            gen += 1
            for k in range(blocks):
                os.pwrite(f, b"%08d" % gen * 8192, k << 16)
        print("wrote", gen, flush=True)
    elif kind == "grab":           # anything of root's that shows up where ben can see it
        print("ready", flush=True)
        end = time.time() + float(a[1])
        while time.time() < end:
            for d, _, f in os.walk(a[0]):
                for n in f:
                    try:
                        if "SECRETHASH" in open(d + "/" + n, errors="ignore").read(100):
                            print("got " + n, flush=True)
                            return
                    except OSError:
                        pass


def conf():
    return dict(l.strip().split("=", 1) for l in open(ROOT + "/etc/g4linux/backup.conf"))


def clone(owner, folder_mode=0o755, key=b""):
    """Ben's own stick, with the backup disk's UUID and folders, mounted by his desktop"""
    c = conf()
    new_disk(300, opts=("-U", c["uuid"]))
    media = T + "/media"
    os.makedirs(media, exist_ok=True)
    sh("mount", "-o", "nosuid,nodev", DEV, media)
    f = media + "/G4 Linux Backups"
    m = f + "/" + c["folder"]
    os.makedirs(m)
    put(f + "/format", b"g4-backup 1\n", 0)
    put(m + "/mac", b"name=x\n", 0)
    if key:
        put(m + "/key", key, 0, 0o600)
    os.chown(m, owner, owner)
    os.chmod(f, folder_mode)
    return media, m


def t_swapped():
    """Another disk in the backup disk's place, made to turn root against the Mac"""
    a, b = fresh_homes(5)
    put(a + "/private", b"AROHA-SECRET", A, 0o600)
    g4("setup", new_disk(100))
    media, m = clone(0, 0o700, open(ROOT + "/etc/g4linux/backup.key", "rb").read())     # (all as it should be, and the racer is root)
    vic = T + "/victim"
    landed = 0
    won = 0
    for i in range(60):
        shutil.rmtree(vic, ignore_errors=True)
        os.makedirs(vic)
        os.chmod(vic, 0o700)
        put(vic + "/manifest", b"mine", 0)
        for x in set(os.listdir(m)) - {"mac", "key"}:
            (shutil.rmtree if os.path.isdir(m + "/" + x) and not os.path.islink(m + "/" + x) else os.unlink)(m + "/" + x)
        late = i >= 40
        p = racer("exchange", m, vic, *["late"] * late, uid=0)
        r = g4("run", uid=B)
        landed += "swapped" in p.communicate()[0]
        ends = [x for x in os.listdir(m) if x[0] == "0"]
        false_ = r.st == 0 and [x for x in ends if os.path.islink(m + "/" + x)] or r.st and ends
        if false_:
            break
        if stat.S_IMODE(os.lstat(vic).st_mode) != 0o700 or os.listdir(vic) != ["manifest"]:
            won = i + 1
            break
    ok(not false_, "nor is what was swapped in ever called a finished backup", (i, r.st, r.err, false_))
    ok(landed > 15, "(it was swapped %d times of %d)" % (landed, i + 1))        # (on a busy machine many come too late)
    ok(not won, "a link swapped in as it starts: root touches nothing outside the disk", (won, os.listdir(vic)))
    sh("umount", media)
    media, m = clone(B)
    r = g4("run", uid=B)
    ok(r.st and not sh("sh", "-c", "find '%s' -path '*home/aroha*'" % m), "aroha's files don't go on ben's stick", (r.st, r.err))
    sh("umount", media)
    # all of it root's, as he can make it on his own computer
    media, m = clone(0)
    r = g4("run", uid=B)
    ok(r.st and not sh("sh", "-c", "find '%s' -path '*home/aroha*'" % m), "nor on one with only the same number and names", (r.st, r.err))
    sh("umount", media)
    # even the real disk's secret known: its last backup is links to somewhere else
    sec = T + "/fakeetc"
    shutil.rmtree(sec, ignore_errors=True)
    put(sec + "/shadow", b"root:SECRETHASH:1", 0, 0o600)
    st = os.lstat(sec + "/shadow")
    key = ROOT + "/etc/g4linux/backup.key"
    for where in ("home/ben", "home", "home/ben/Documents"):
        media, m = clone(0, 0o700, open(key, "rb").read() if os.path.exists(key) else b"x")
        for d in ("", "/Documents"):
            put(b + d + "/shadow", b"?" * st.st_size, B, 0o600, st.st_mtime_ns)
        for i in range(12):
            put("%s/zz/%d" % (b, i), rnd.randbytes(1 << 20), B)
        s = m + "/000001_2026-01-01_00-00-00/" + where
        os.makedirs(os.path.dirname(s))
        os.makedirs(sec + "/ben", exist_ok=True)
        put(sec + "/ben/shadow", b"root:SECRETHASH:1", 0, 0o600, st.st_mtime_ns)
        os.symlink(sec, s)
        p = racer("grab", m, "4", uid=0)
        r = g4("run", uid=B)
        got = p.communicate()[0]
        ok(r.st == 0 and "got" not in got, "a last backup whose %s is a link: root's file isn't copied from it, even for a moment" % where, (got, r.st, r.err))
        sh("umount", media)


def t_oldlink():
    for who, whose in ((B, "ben's own link"), (0, "a link of root's")):      # (rsync refuses the one, and follows the other)
        old_link(who, whose)


def old_link(who, whose):
    """A link in ben's own last backup, a folder in its place now: root doesn't go where the link did"""
    a, b = fresh_homes(5)
    put(a + "/private", b"AROHA-SECRETHASH!", A, 0o600)
    st = os.lstat(a + "/private")
    u = new_disk(200)
    g4("setup", u)
    g4("run")
    s1 = snaps()[-1]
    # ways there: the file itself, by its folder; a backup of it, from the disk's root, and from where the link is; the secret key
    at = "%s/run/g4-backup/disk/G4 Linux Backups/%s" % (ROOT, conf()["folder"])
    ways = {"live": a, "abs": "%s/%s/home/aroha" % (at, s1), "rel": "../aroha", "up": "../../../%s/home/aroha" % s1, "root": at}
    key = open(ROOT + "/etc/g4linux/backup.key", "rb").read()
    for n, w in ways.items():
        os.symlink(w, b + "/" + n)
        os.lchown(b + "/" + n, who, who)
    ok(g4("run").st == 0, whose + ", in ben's home folder: backed up as a link")
    ks = [os.lstat(ROOT + "/etc/g4linux/backup.key").st_mtime_ns]
    with mounted():
        ks.append(os.lstat(mac() + "/key").st_mtime_ns)
        same = {n: os.readlink("%s/%s/home/ben/%s" % (mac(), snaps()[-1], n)) == w for n, w in ways.items()}
    ok(all(same.values()), "as they are", same)
    for n in ways:
        os.unlink(b + "/" + n)
        put(b + "/" + n + "/private", b"?" * st.st_size, B, 0o600, st.st_mtime_ns)
        put(b + "/" + n + "/key", b"?" * len(key), B, 0o600, ks[1])
        os.chown(b + "/" + n, B, B)
    for i in range(8):
        put("%s/zz/%d" % (b, i), rnd.randbytes(1 << 20), B)
    r = g4("run")
    s3 = snaps()[-1]
    with mounted():
        h = "%s/%s/home/ben/" % (mac(), s3)
        got = {n: (open(h + n + "/private", "rb").read()[:1], open(h + n + "/key", "rb").read()[:1]) for n in ways}
    ok(r.st == 0 and all(v == (b"?", b"?") for v in got.values()), "folders where they were: what's backed up is ben's", (r.st, got, r.err[-300:]))
    ok(state()["problems"] == "0", "without a problem", g4("problems").out)
    with mounted():
        x, y = (os.stat("%s/%s/home/ben/Documents/folder 1/file 1.txt" % (mac(), s)).st_ino for s in (s1, s3))
    ok(x == y, "and unchanged files are still kept once")


def t_asperson():
    """An administrator restores for ben from a disk made to do harm"""
    a, b = fresh_homes(5)
    g4("setup", new_disk(100))
    g4("run")
    s = snaps()[-1]
    with mounted(False):
        d = mac() + "/" + s
        body = b"\x7fELFrootshell"
        put(d + "/home/ben/f/tool", body, 0, 0o6755)
        put(d + "/home/ben/f/cap", body, B, 0o755)
        os.setxattr(d + "/home/ben/f/cap", "security.capability", bytes.fromhex("0100000200040000000000000000000000000000"))
        os.setxattr(d + "/home/ben/f/cap", "trusted.x", b"1")
        os.mknod(d + "/home/ben/f/zdev", 0o666 | stat.S_IFBLK, os.makedev(253, 0))
        os.chown(d + "/home/ben/f", B, B)
        ls = open(d + "/manifest", "rb").read().split(b"\n")[:-2]
        h = hashlib.md5(body).hexdigest().encode()
        ls += [b"d - 0 home/ben/f", b"f %s %d home/ben/f/cap" % (h, len(body)), b"f %s %d home/ben/f/tool" % (h, len(body)), b"o - 0 home/ben/f/zdev"]
        t = b"\n".join(ls) + b"\n"
        open(d + "/manifest", "wb").write(t + b"end %d %s\n" % (len(ls), hashlib.md5(t).hexdigest().encode()))
    for x in ("f", "f/tool", "f/zdev"):
        shutil.rmtree(b + "/f", ignore_errors=True)
        g4("restore", s, x, "--user", "ben")
        bad = [(k, e["mode"], e["uid"], e["xattr"]) for k, e in look(b).items() if k[:1] == b"f" and (
            e["uid"] != B or stat.S_ISBLK(e["mode"]) or [n for n in e["xattr"] if not n.startswith(("user.", "system."))])]
        ok(not bad, x + ": no program or device of root's, no powers: all of it ben's", bad)
    vic = T + "/victim"
    shutil.rmtree(vic, ignore_errors=True)
    os.makedirs(vic)
    os.rename(b + "/Documents", b + "/D2")
    os.symlink(vic, b + "/Documents")
    r = g4("restore", s, "Documents/folder 0/file 0.txt", "--user", "ben")
    ok(not os.listdir(vic), "and ben's link to somewhere of root's leads it nowhere", r.err)


def locked_things(a):
    """Folders their owner can't write in, with a tag: rsync, when it isn't root, brings those back empty"""
    for d in ("/locked", "/locked/in", "/locked/in/deeper"):
        put(a + d + "/file", b"in " + d.encode())
        put(a + d + "/other", b"also in " + d.encode())
    os.link(a + "/locked/file", a + "/locked/in/linked")
    os.makedirs(a + "/shut/away")
    for d in ("/shut/away", "/shut", "/locked/in/deeper", "/locked/in", "/locked"):
        os.setxattr(a + d, "user.g4.view", b"list")
        os.chown(a + d, A, A)
        os.utime(a + d, ns=(10 ** 18 + 7, 10 ** 18 + 7))
        os.chmod(a + d, 0o500 if "locked" in d else 0o555)


def t_locked():
    """Read-only folders come back whole, and read-only"""
    a, b = fresh_homes(5)
    locked_things(a)
    put(ROOT + "/etc/skel/.bashrc", b"skel", 0)
    u = new_disk(100)
    g4("setup", u)
    ok(g4("run").st == 0, "a home folder with locked folders")
    s = snaps()[-1]
    orig = look(a)
    part = lambda top, d=b"locked": {k: v for k, v in look(top).items() if k == d or k.startswith(d + b"/")}
    want = {k: v for k, v in orig.items() if k == b"locked" or k.startswith(b"locked/")}
    left = lambda h: [n for n in os.listdir(h) if n.startswith(".g4-restore")]
    r = g4("restore", s, "locked", "--replace", uid=A)
    ok(r.st == 0 and not differ(want, part(a)) and not left(a), "one, over the one that's here", (r.st, r.err[-400:], differ(want, part(a))[:3], left(a)))
    t = glob.glob(a + "/.local/share/Trash/files/locked")
    ok(len(t) == 1 and len(os.listdir(t[0])) == 3 and stat.S_IMODE(os.stat(t[0]).st_mode) == 0o500, "which is in the Trash, as it was", t)
    r = g4("restore", s, "locked", "--keep-both", uid=A)
    ok(r.st == 0 and len([n for n in os.listdir(a) if n.startswith("locked")]) == 2 and not left(a), "or beside it", (r.st, r.err[-400:]))
    shutil.rmtree(a + "/locked")
    r = g4("restore", s, "locked", uid=A)
    ok(r.st == 0 and not differ(want, part(a)), "or where it was", (r.st, r.err[-400:], differ(want, part(a))[:3]))
    shutil.rmtree(a + "/locked/in")
    put(a + "/locked/file", b"changed since")
    os.chmod(a + "/locked", 0o500)
    r = g4("restore", s, ".", "--merge", uid=A)
    ok(r.st == 0 and not differ(want, part(a)) and not differ({k: v for k, v in orig.items() if k.startswith(b"shut")}, part(a, b"shut")),
       "everything, put back in place", (r.st, r.err[-400:], differ(want, part(a))[:3]))
    home = account("hemi", 1007)
    r = g4("import", "backup", u, scan()[0]["mac"], "latest", "aroha", "hemi")
    mine = {k: dict(v, uid=1007, gid=1007) for k, v in want.items()}
    ok(r.st == 0 and not differ(mine, part(home)), "and in a new account", (r.st, r.err[-400:], differ(mine, part(home))[:3]))


def t_nothome():
    """Home folders that aren't there, or are somewhere else"""
    a, b = fresh_homes(10)
    g4("setup", new_disk(200))
    g4("run")
    ok(state()["problems"] == "0", "all there: clean", g4("problems").out)
    os.rename(b, b + ".gone")
    r = g4("run")
    p = g4("problems").out
    ok(r.st == 0 and state()["problems"] != "0" and b in p and "Ben" in p, "ben's home folder has gone: said, by name, and it isn't called clean", p)
    att = ROOT + "/run/g4-backup/desktop/attention"
    ok(os.path.exists(att) and "Ben" in open(att).read(), "and the desktop is told")
    os.makedirs(b)
    os.chown(b, B, B)
    # (the last backup had none of ben's: compared with one that did only while that's the newest)
    put(ROOT + "/etc/fstab", ("/dev/sdz1 %s ext4 defaults 0 2\n" % b).encode(), 0)
    r = g4("run")
    ok(r.st == 0 and "mounted" in g4("problems").out, "its disk isn't mounted (by fstab): said", g4("problems").out)
    os.unlink(ROOT + "/etc/fstab")
    os.rmdir(b)
    os.rename(b + ".gone", b)
    g4("run")
    ok(state()["problems"] == "0" and not os.path.exists(att), "back again: clean, and nothing to say", g4("problems").out)
    os.rename(b, b + ".gone")
    os.makedirs(b)
    g4("run")
    ok("empty" in g4("problems").out, "empty where it wasn't before: said", g4("problems").out)
    os.rmdir(b)
    os.rename(b + ".gone", b)
    # another disk in somebody's home folder
    os.makedirs(a + "/Photos")
    os.makedirs(a + "/.cache/doc")
    for d in ("/Photos", "/.cache/doc"):
        sh("mount", "-t", "tmpfs", "none", a + d)
    try:
        put(a + "/Photos/1.jpg", b"photo")
        r = g4("run")
        p = g4("problems").out
        ok(r.st == 0 and state()["problems"] == "1" and a + "/Photos" in p, "another disk mounted in it: named", p)
        put(a + "/.config/g4linux/backup-leave-out", b"Photos\n")
        g4("run")
        ok(state()["problems"] == "0", "unless its owner left it out", g4("problems").out)
    finally:
        for d in ("/Photos", "/.cache/doc"):
            sh("umount", a + d)


def t_apart():
    """/home on a partition of its own, on the Mac's own disk (older G4s with a big disk)"""
    img, at, old = T + "/apart.img", ROOT + "/home", HOMES
    shutil.rmtree(HOMES, ignore_errors=True)
    with open(img, "wb") as f:
        f.truncate(420 << 20)
    subprocess.run(["sfdisk", "-q", img], input="label: gpt\nsize=200M, name=g4home\nsize=200M, name=other\n", text=True, check=True, stdout=subprocess.DEVNULL)
    lo = sh("losetup", "-P", "--show", "-f", img).strip()
    mounted_at = []
    try:
        for i, n in ((1, "g4home"), (2, "other")):
            sh("mkfs.ext4", "-q", "-F", "-L", n, lo + "p%d" % i)
        a, b = fresh_homes(3)
        shutil.rmtree(HOMES)
        os.makedirs(HOMES)
        os.makedirs(at)
        for d in (HOMES, at):
            sh("mount", lo + "p1", d)
            mounted_at.append(d)
        for u, h in ((A, a), (B, b)):
            put(h + "/Documents/mine.txt", b"on the other partition", u)
            for d in (h, h + "/Documents"):
                os.chown(d, u, u)
        put(ROOT + "/etc/fstab", ("UUID=%s %s ext4 noatime 0 2\n" % (sh("blkid", "-p", "-o", "value", "-s", "UUID", lo + "p1").strip(), HOMES)).encode(), 0)
        for i in (1, 2):
            sh("udevadm", "trigger", "--action=change", "--name-match=%sp%d" % (lo, i), check=False)
        sh("udevadm", "settle", check=False)
        u = new_disk(100)
        listed = [dict(l.split("=", 1) for l in x.strip().split("\n") if "=" in l) for x in g4("disks").out.split("\n\n")]
        ours = [d for d in listed if d.get("device", "").startswith(lo + "p")]
        ok(len(ours) == 2 and all(d["usable"] == "0" for d in ours), "neither partition of that disk is offered for backups", ours or g4("disks").out[:600])
        g4("setup", u)
        r = g4("run")
        ok(r.st == 0 and state()["problems"] == "0", "backed up", (r.err, g4("problems").out))
        s = snaps()[-1]
        same_as_backup(a, "aroha", s, "with what's in it")
        os.unlink(a + "/Documents/mine.txt")
        r = g4("restore", s, "Documents/mine.txt", uid=A)
        ok(r.st == 0 and open(a + "/Documents/mine.txt").read() == "on the other partition", "and it comes back", r.err)
        r = g4("restore", s, "Documents", "--replace", uid=A)
        ok(r.st == 0 and os.path.exists(a + "/.local/share/Trash/files/Documents/mine.txt"), "and what it replaces goes in the Trash there", r.err)
        # not mounted: what's in its place is the system's partition
        while mounted_at:
            sh("umount", mounted_at.pop())
        for d in (a, a + "/Elsewhere"):
            os.makedirs(d)
            os.chown(d, A, A)
        for x in ((".", "--merge"), ("Documents",), ("Documents", "--to", a + "/Elsewhere")):
            r = g4("restore", s, *x, uid=A)
            ok(r.st == 1 and "mounted" in r.err and os.listdir(a) == ["Elsewhere"] and not os.listdir(a + "/Elsewhere"), "not mounted: nothing is restored into its place (%s)" % x[0], (r.st, r.err, os.listdir(a)))
        g4("scan")
        put(ROOT + "/etc/skel/.bashrc", b"skel", 0)
        home = account("hemi", 1007)
        was = look(home)
        r = g4("import", "backup", u, conf()["folder"], "latest", "aroha", "hemi")
        ok(r.st == 1 and "mounted" in r.err and look(home) == was, "nor brought into a new account", (r.st, r.err))
    finally:
        for d in mounted_at:
            sh("umount", d)
        sh("losetup", "-d", lo)


def t_room():
    """Room is made for what files really take, and for no more"""
    a, b = fresh_homes(5)
    g4("setup", new_disk(200, opts=("-m", "0")))
    for i in range(4):
        put(a + "/Pictures/vid", rnd.randbytes(40 << 20))
        g4("run")
    n = snaps()
    put(a + "/Pictures/vid", rnd.randbytes(40 << 20))
    os.makedirs(a + "/VMs")
    with open(a + "/VMs/machine.img", "wb") as f:
        f.truncate(2 << 30)
        f.write(b"boot" * 1000)
    r = g4("run")
    left = [s for s in snaps() if s in n]
    ok(r.st == 0, "a 2 GB file that's nearly all hole doesn't stop the backup", r.err)
    ok(len(left) >= len(n) - 1, "and only as many old backups go as must", (n, left))
    # out of places for files, not of bytes
    fresh_homes(10)
    g4("setup", new_disk(100, opts=("-N", "500")))
    for i in range(14):
        for k in range(20):
            put("%s/n/%d" % (a, k), rnd.randbytes(100))
        r = g4("run")
        if r.st:
            break
    ok(r.st == 0 and len(snaps()) < 14, "a disk that can hold no more files: the oldest backups go", (i, r.st, r.err, len(snaps())))
    for k in range(600):
        put("%s/many/%d" % (a, k), b"x")
    was = snaps()
    r = g4("run")
    ok(r.st == 8 and "files" in r.err and snaps() == was and os.path.exists(ROOT + "/run/g4-backup/desktop/attention"), "more than it could ever hold: said, and nothing deleted", (r.st, r.err))


def t_partly():
    """A backup with a file in it that its owner can't read, or a damaged list"""
    a, b = fresh_homes(20)
    put(a + "/Documents/made-with-sudo", b"r", 0, 0o600)
    put(a + "/Documents/locked/x", b"r", 0, 0o600)
    os.chmod(a + "/Documents/locked", 0o700)
    g4("setup", new_disk(100))
    g4("run")
    s = snaps()[-1]
    want = {k for k in look(a) if k.startswith(b"Documents")} - {b"Documents/made-with-sudo", b"Documents/locked/x"}
    os.makedirs(a + "/back")
    os.chown(a + "/back", A, A)
    r = g4("restore", s, "Documents", "--to", a + "/back", uid=A)
    ok(want == {k for k in look(a + "/back") if k}, "a folder: all of it that can be read comes back", (r.st, r.err))
    ok(r.st == 10 and "missing Documents/made-with-sudo\n" in r.out and "missing Documents/locked\n" in r.out, "and what's missing is named", (r.st, r.out))
    r = g4("restore", s, ".", "--to", a + "/back", uid=A)
    h = [x for x in os.listdir(a + "/back") if x.startswith("Home")]
    ok(r.st == 10 and h and want <= set(look(a + "/back/" + h[0])), "the whole home folder too", (r.st, r.err))
    shutil.rmtree(a + "/Documents")
    r = g4("restore", s, ".", "--merge", uid=A)
    ok(r.st == 10 and want <= set(look(a)) and "missing Documents/made-with-sudo\n" in r.out, "and put back over the one there", (r.st, r.err))
    r = g4("restore", s, "Documents/made-with-sudo", uid=A)
    ok(r.st == 1 and not os.path.exists(a + "/Documents/made-with-sudo") and "made-with-sudo" in r.err, "only that one: nothing to give, and it says so", (r.st, r.out, r.err))
    # a folder where the backup has a file
    os.unlink(a + "/Documents/folder 1/file 1.txt")
    put(a + "/Documents/folder 1/file 1.txt/inside", b"new work")
    os.chown(a + "/Documents/folder 1/file 1.txt", A, A)
    r = g4("restore", s, ".", "--merge", uid=A)
    ok(sh("find", a, "-name", "inside") and "file 1.txt" in r.out + r.err and r.st, "a folder with new work where a file was: kept, and said", (r.st, r.out, r.err))
    # the list
    with mounted(False):
        p = "%s/%s/manifest" % (mac(), s)
        with open(p, "r+b") as f:
            f.seek(100)
            f.write(b"\n\n")
    f = "Documents/folder 2/file 2.txt"
    r = g4("restore", s, f, "--to", a + "/back", uid=A)
    ok(r.st == 7, "the list is damaged: a file isn't given as if it were good", (r.st, r.err))
    r = g4("restore", s, f, "--to", a + "/back", "--anyway", uid=A)
    ok(r.st == 0 and os.path.exists(a + "/back/file 2.txt"), "--anyway gets it", (r.st, r.err))
    ok(g4("restore", s, "none such", "--to", a + "/back", "--anyway", uid=A).st == 1, "but not one that isn't there")


def t_partkept():
    """Replace, when only part of it can be read: the one that's here stays"""
    a, b = fresh_homes(8)
    put(a + "/Documents/sudo-made", b"backed up, only root's to read", 0, 0o600)
    g4("setup", new_disk(100))
    g4("run")
    s = snaps()[-1]
    os.chown(a + "/Documents/sudo-made", A, A)
    put(a + "/Documents/sudo-made", b"NEWER WORK", A)
    before = look(a + "/Documents")
    for n, how in enumerate(("--replace", "--replace", "--keep-both")):
        r = g4("restore", s, "Documents", how, uid=A)
        parts = sorted(x for x in os.listdir(a) if x.startswith("Documents (part, from "))
        ok(r.st == 10 and not differ(before, look(a + "/Documents")), how + ": what's here is as it was, all of it", (r.st, r.out, r.err[-300:]))
        ok(not os.path.exists(a + "/.local/share/Trash/files/Documents"), "and not in the Trash")
        ok(len(parts) == n + 1 and all(os.path.exists(a + "/" + x + "/folder 1/file 1.txt") for x in parts), "the part that could be read is beside it", os.listdir(a))
        ok("missing Documents/sudo-made\n" in r.out and ("kept %s/Documents\n" % a in r.out) == (how == "--replace"), "and it says so", r.out)
    r = g4("restore", s, "Documents", "--replace", "--user", "aroha")
    ok(r.st == 0 and open(a + "/Documents/sudo-made", "rb").read().startswith(b"backed up") and os.path.exists(a + "/.local/share/Trash/files/Documents/sudo-made"),
       "an administrator, who can read all of it: replaced", (r.st, r.out, r.err))


def t_readpower():
    """An administrator restores for aroha: only what reads the backup may read everything"""
    a, b = fresh_homes(20)
    put(a + "/Documents/sudo-made", b"r", 0, 0o600)
    os.makedirs(a + "/Documents/shut")
    put(a + "/Documents/shut/x", b"x")
    os.chown(a + "/Documents/shut", A, A)
    os.chmod(a + "/Documents/shut", 0o555)
    g4("setup", new_disk(100))
    g4("run")
    s = snaps()[-1]
    os.makedirs(a + "/back")
    os.chown(a + "/back", A, A)
    log = T + "/power"
    for how in (("Documents", "--replace"), ("Documents", "--keep-both"), (".", "--to", a + "/back"), (".", "--merge")):
        if os.path.exists(log):
            os.unlink(log)
        r = subprocess.run(["strace", "-f", "-qq", "-o", log, "-e", "trace=capset,execve,clone,clone3,fork,vfork,openat,rename,renameat,renameat2,mkdir,mkdirat,"
                            "unlink,unlinkat,rmdir,chmod,fchmodat,fchmod,symlink,symlinkat,link,linkat,lchown,fchownat,lsetxattr,utimensat", ENGINE, "restore", s, *how, "--user", "aroha"],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env={"ASAN_OPTIONS": "detect_leaks=0"})
        power, handed, bad, wrote = {}, {}, [], 0
        parent = {}
        for l in open(log, errors="replace"):
            m = re.match(r"(\d+) +(?:<\.\.\. )?(?:clone3?|v?fork)\b.*= (\d+)$", l)
            if m:
                parent[m[2]] = m[1]
        for l in open(log, errors="replace"):
            pid, _, c = l.partition(" ")
            c = c.strip()
            if c.startswith(("---", "+++")):
                continue
            if pid not in power and parent.get(pid) in power:
                power[pid], handed[pid] = power[parent[pid]], handed[parent[pid]]
            if c.startswith(("clone", "fork", "vfork")):
                continue
            if c.startswith("<..."):
                continue
            elif c.startswith("capset("):
                power[pid] = "effective=1<<CAP_DAC_READ_SEARCH" in c
                handed[pid] = "inheritable=1<<CAP_DAC_READ_SEARCH" in c
            elif c.startswith("execve(") and "= -1" not in c:
                power[pid] = handed.get(pid)
            elif pid in power and (not c.startswith("openat(") or re.search("O_WRONLY|O_RDWR|O_CREAT", c)) and "/dev/null" not in c and "/proc/" not in c:
                wrote += 1
                if power[pid]:
                    bad.append(c[:120])
        ok(r.returncode == 0 and wrote > 20 and True in power.values() and not bad, "%s: nothing is written with the power to read everything" % " ".join(how).replace(a, "~"),
           (r.returncode, wrote, len(bad), bad[:3], r.stderr[-300:]))
    ok(os.stat(a + "/Documents/shut").st_mode & 0o777 == 0o555 and os.stat(a + "/Documents/sudo-made").st_uid == A, "and all of it is there, as it should be")


def t_systemroot():
    """The system's settings: not all their folders are root's alone (portage's home, polkit's rules), so root's rsync has nothing but them to read"""
    a, b = fresh_homes(3)
    sec = T + "/fakeroot"
    shutil.rmtree(sec, ignore_errors=True)
    p = ROOT + "/var/lib/portage/home"
    for i in range(800):
        put(sec + "/%d" % i, b"root:SECRETHASH:1", 0, 0o600)
        put(p + "/d/%d" % i, b"?" * 17, B)
    for x in (p, p + "/d"):
        os.chown(x, B, B)
    g4("setup", new_disk(300))
    g4("set", "system=yes")
    got, st = 0, []
    for i in range(6):
        q = racer("flip", p, sec, "120")
        st.append(g4("run").st)
        q.kill()
        q.communicate()
        with mounted():
            s = mac() + "/" + snaps()[-1] + "/system"
            got += len(sh("grep", "-rl", "SECRETHASH", s, check=False).split())
            etc = sh("find", s, "-name", "machine-id")
    ok(not got, "a folder swapped for a link while root reads it: nothing from where the link leads", (got, st))
    ok(etc, "and the settings are all in it")


def t_cutoff():
    """An update that was cut off as its files changed places isn't in a backup: it would be finished on a Mac that's another by then"""
    fresh_homes(1)
    at = "/var/lib/g4linux"
    for n in ("image/journal", "image/new/n1", "image/packages", "image.done/new/n1", "image-packages", "update-made", "pictures/image.png"):
        put(f"{ROOT}{at}/{n}", b"x", 0)
    g4("setup", new_disk(200), "--system", "yes")
    r = g4("run")
    with mounted():
        s = mac() + "/" + snaps()[-1] + "/system" + at
        here = sorted(os.path.relpath(f"{d}/{n}", s) for d, _, fs in os.walk(s) for n in fs if not f"{d}/{n}".startswith(s + "/backup"))
    ok(r.st == 0 and {"update-made", "pictures/image.png"} <= set(here) and not [n for n in here if n.startswith("image")], "it isn't, and all beside it is", (r.st, here))


def t_newface():
    """The picture chosen in the assistant stays, and the backup's own isn't called damaged"""
    a, b = fresh_homes(5)
    put(a + "/.face", b"old picture", A)
    u = new_disk(200)
    g4("setup", u)
    g4("run")
    e = [x for x in scan() if x["login"] == "aroha"][0]
    h = account("hemi", 1007)
    put(h + "/.face", b"picture just chosen", 1007)
    r = g4("import", "backup", u, e["mac"], "latest", "aroha", "hemi")
    ok(r.st == 0 and "lost 0" in r.out and not [f for f in os.listdir(h) if f.startswith("Not Brought")], "nothing's said to be lost", (r.st, r.out[-200:], r.err))
    ok(open(h + "/.face", "rb").read() == b"picture just chosen", "the picture is the new one")
    h = account("hemi", 1007)
    r = g4("import", "backup", u, e["mac"], "latest", "aroha", "hemi")
    ok(r.st == 0 and open(h + "/.face", "rb").read() == b"old picture", "none chosen: the backup's", (r.st, r.err))


def t_checkpulled():
    """The disk pulled out while what came from it is being read back from the Mac's own: all that had come stays"""
    fresh_homes(2)
    u = new_disk(200)
    os.makedirs(MNT, exist_ok=True)
    sh("mount", DEV, MNT)
    want = old_home(MNT + "/hana")
    for i in range(3000):
        want["Pictures/%d.raw" % i] = d = rnd.randbytes(9000)
        put(MNT + "/hana/Pictures/%d.raw" % i, d, 0)
    sh("umount", MNT)
    put(ROOT + "/etc/g4linux/setup-pending", b"", 0)
    home = account("hemi", 1007)
    p = subprocess.Popen([ENGINE, "import", "copy", u, "hana", "hemi"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={"ASAN_OPTIONS": "detect_leaks=0"})
    try:
        for l in p.stdout:
            if l == b"checking\n":
                break
        worker = [int(x) for x in sh("pgrep", "-P", str(p.pid), check=False).split()]
        for w in worker:                           # (it looks for its disk every three seconds: held up for that long, in the middle)
            os.kill(w, signal.SIGSTOP)
        put(GONE, b"", 0)
        time.sleep(3.5)
        for w in worker:
            os.kill(w, signal.SIGCONT)
        out, err = p.communicate(timeout=600)
    finally:
        if os.path.exists(GONE):
            os.unlink(GONE)
    ok(p.returncode == 5 and b"disconnected" in err, "the disk pulled out as the copies are read back: that's what is said", (p.returncode, out[-300:], err))
    lost = [n for n, d in want.items() if n.startswith("Pictures/") and (not os.path.isfile(home + "/" + n) or open(home + "/" + n, "rb").read() != d)]
    ok(not lost, "and none of what had come is taken away", (len(lost), lost[:5]))
    r = g4("import", "copy", u, "hana", "hemi")
    ok(r.st == 0, "connected again, it's finished", (r.st, r.out[-300:], r.err))
    check_copy(home, want, 1007, "and all of it is there")


def t_othersource():
    """An import cut short, and then another disk's files, or none"""
    fresh_homes(2)
    u = new_disk(400)
    os.makedirs(MNT, exist_ok=True)
    sh("mount", DEV, MNT)
    want = {}
    for n in ("one", "two"):
        want[n] = old_home(MNT + "/" + n)
        want[n].pop(".config/g4linux/dock.conf")       # (names hana's home folder: t_bring's)
        put(MNT + "/" + n + "/.face", n.encode(), 0)
        os.makedirs(MNT + "/" + n + "/Pictures/shut")
        put(MNT + "/" + n + "/Pictures/shut/x", n.encode(), 0)
        os.chmod(MNT + "/" + n + "/Pictures/shut", 0o555)
        for i in range(60):
            want[n]["Pictures/%s %d" % (n, i)] = d = rnd.randbytes(1 << 20)
            put(MNT + "/%s/Pictures/%s %d" % (n, n, i), d, 0)
    os.chmod(MNT + "/one", 0o500)
    sh("umount", MNT)
    put(ROOT + "/etc/g4linux/setup-pending", b"", 0)

    def cut(which="one", wait=True):
        for _ in range(12):
            h = account("hemi", 1007)
            p = subprocess.Popen([ENGINE, "import", "copy", u, which, "hemi"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={"ASAN_OPTIONS": "detect_leaks=0"})
            end = time.time() + 60                 # (as soon as some of it is here)
            while p.poll() is None and time.time() < end and not (os.path.isdir(h + "/Pictures") and [x for x in os.listdir(h + "/Pictures") if x.startswith(which + " ")]):
                time.sleep(.005)
            p.send_signal(signal.SIGTERM)
            p.communicate()
            if wait:                               # (its rsync takes a moment more)
                with open(ROOT + "/run/g4-backup/lock") as f:
                    fcntl.flock(f, fcntl.LOCK_EX)
            files = {x for x in os.listdir(h + "/Pictures") if x[0] != "."} if os.path.isdir(h + "/Pictures") else set()
            if p.returncode and [x for x in files if x.startswith(which + " ")]:
                return h, files
        raise Exception("never cut short with something there")

    h, n = cut()
    os.makedirs(ROOT + "/home", exist_ok=True)
    sh("mount", "-t", "tmpfs", "-o", "size=40m", "tmpfs", ROOT + "/home")
    r1, r2 = (g4("import", "--measure", "copy", u, w, "-").st for w in ("one", "two"))
    sh("umount", ROOT + "/home")
    ok(r1 == 0 and r2 == 8, "the rest of the same one isn't measured as if none of it were here", (r1, r2))
    r = g4("import", "copy", u, "two", "hemi")
    ok(r.st == 0 and "aside Brought Before\n" in r.out, "another source can be chosen", (r.st, r.out[:300], r.err, sorted(n), os.listdir(h)))
    check_copy(h, want["two"], 1007, "and all of it is brought")
    old = h + "/Brought Before"
    ok({x for x in os.listdir(old + "/Pictures") if x[0] != "."} == n and not [x for x in os.listdir(h + "/Pictures") if x.startswith("one ")],
       "what the first one brought is in a folder of its own, all of it", (n ^ set(os.listdir(old + "/Pictures")), os.listdir(h + "/Pictures")))
    ok(open(h + "/.face", "rb").read() == b"two", "the picture is the second one's")
    ok(os.path.isfile(h + "/.config/g4linux/setup-user"), "the assistant's marker is where it was")
    ok(g4("import", "copy", u, "one", "hemi").st == 6, "and then never again")
    # twice cut short, the second time another one, then the first after all
    h, n = cut(wait=False)
    p = subprocess.Popen([ENGINE, "import", "copy", u, "two", "hemi"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={"ASAN_OPTIONS": "detect_leaks=0"})
    time.sleep(.3)
    p.kill()
    p.communicate()
    r = g4("import", "copy", u, "one", "hemi")
    ok(r.st == 0, "one, then two, then one again", (r.st, r.out[-300:], r.err))
    check_copy(h, want["one"], 1007, "all of the last one")
    # nothing after all
    h, n = cut()
    os.chmod(h, 0o500)
    r = g4("import", "--none", "hemi")
    ok(r.st == 0 and stat.S_IMODE(os.stat(h).st_mode) == 0o750 and {x for x in os.listdir(h + "/Pictures") if x[0] != "."} == n, "none after all: what's here stays, and the folder has its own permissions", (r.st, r.err))
    ok(g4("import", "copy", u, "two", "hemi").st == 6 and g4("import", "--none", "hemi").st == 0, "and it's over")
    # an account in use, not being set up
    h, n = cut()
    os.unlink(ROOT + "/etc/g4linux/setup-pending")
    before = look(h)
    r1, r2 = g4("import", "copy", u, "two", "hemi"), g4("import", "--none", "hemi")
    ok(r1.st == 6 and r2.st == 0 and not differ(before, look(h)), "once the Mac is set up, nothing's moved or brought", (r1.st, r1.err, r2.st, differ(before, look(h))[:3]))


def t_deep():
    a, b = fresh_homes(3)
    g4("setup", new_disk(100))

    def dig(top, n):
        d = os.open(top, os.O_RDONLY)
        for i in range(n):
            os.mkdir("a", dir_fd=d)
            e = os.open("a", os.O_RDONLY, dir_fd=d)
            os.fchown(e, B, B)
            os.close(os.open("f", os.O_CREAT | os.O_WRONLY, dir_fd=e))
            os.close(d)
            d = e
        os.close(d)
    dig(b, 1200)
    r = g4("run")
    ok(r.st == 0, "folders 1200 deep: backed up", (r.st, r.err))
    with mounted(False):
        os.makedirs(mac() + "/.deleting-000099")
        dig(mac() + "/.deleting-000099", 6000)
    sh("rm", "-rf", b + "/a")
    put(b + "/new", b"n", B)
    r = g4("run")
    with mounted():
        ok(r.st == 0 and not [x for x in os.listdir(mac()) if x[0] == "."], "6000 deep, left by a deletion cut short: cleared away", (r.st, os.listdir(mac())))
    r = g4("remove", snaps()[0])
    ok(r.st == 0 and len(snaps()) == 1, "and the backup can be deleted", r.err)
    p = subprocess.run(["prlimit", "--nofile=64", ENGINE, "verify"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={"ASAN_OPTIONS": "detect_leaks=0"})
    ok(p.returncode == 0, "the rest is good", p.stderr)


def t_tags():
    a, b = fresh_homes(5)
    put(b + "/tagged", b"x" * 10, B)
    os.setxattr(b + "/tagged", "user.big", b"v" * 2000)
    os.setxattr(b + "/tagged", "user.small", b"v")
    g4("setup", new_disk(100, opts=("-b", "1024")))
    r = g4("run")
    p = g4("problems").out
    ok(r.st == 0, "a tag too big for the disk (1 KB blocks) doesn't stop the backup", (r.st, r.err))
    ok(p.startswith("home/ben/tagged: ") and "tag user.big" in p, "and is named", p)
    if r.st:
        return
    with mounted():
        f = "%s/%s/home/ben/tagged" % (mac(), snaps()[-1])
        ok(open(f).read() == "x" * 10 and "user.big" not in os.listxattr(f), "the file is there without it", os.listxattr(f))
    ok(g4("run").st == 0 and g4("verify", "--all").st == 0, "and again")


def look_in(uid):
    q = subprocess.Popen([ENGINE, "browse"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env={"PKEXEC_UID": str(uid), "ASAN_OPTIONS": "detect_leaks=0"}, text=True)
    lines = []
    while (l := q.stdout.readline().strip()) not in ("end", ""):
        lines.append(l)
    return q, lines


def as_uid(u, *a):
    return subprocess.run(["setpriv", "--reuid=%d" % u, "--regid=%d" % u, "--clear-groups", *a], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True).stdout


def t_numbers():
    """After a clean install, the same people have each other's numbers"""
    a, b = fresh_homes(5)
    put(a + "/diary", b"AROHA-DIARY", A, 0o600)
    put(b + "/plans", b"BEN-PLANS", B, 0o600)
    g4("setup", new_disk(100))
    g4("run")
    s = snaps()[-1]
    t = open(ROOT + "/etc/passwd").read().replace("aroha:x:1000:1000", "aroha:x:1001:1001").replace("ben:x:1001:1001", "ben:x:1000:1000")
    open(ROOT + "/etc/passwd", "w").write(t)
    shutil.rmtree(ROOT + "/etc/g4linux")
    for h, u in ((a, 1001), (b, 1000)):
        sh("chown", "-Rh", "%d:%d" % (u, u), h)
    g4("setup", uuid())

    def sees(uid, login, name):
        q, lines = look_in(uid)
        got = as_uid(uid, "sh", "-c", "cat '%s'/*/home/%s/%s 2>/dev/null; ls -lnR '%s'" % (lines[0][6:], login, name, lines[0][6:])) if lines else ""
        q.stdin.close()
        q.wait()
        return got, lines
    got, lines = sees(1000, "aroha", "diary")
    ok("AROHA" not in got and "diary" not in got, "ben, with aroha's old number, sees nothing of aroha's", got)
    r = g4("restore", s, "diary", "--to", b, uid=1000)
    ok(r.st and not os.path.exists(b + "/diary"), "nor gets it back", (r.st, r.err))
    r = g4("restore", s, "plans", "--to", b + "/new", uid=1000)
    ok(r.st == 11 and "administrator" in r.err, "his own old files: not until an administrator says they're his", (r.st, r.err))
    ok("unlinked ben 1001" in lines, "browse says there are some", lines)
    ok(g4("link", "aroha", "nobody-here").st == 1 and g4("link", "none", "aroha").st == 1, "a link needs two accounts that exist")
    r = g4("link", "aroha", "aroha")
    ok(r.st == 0, "an administrator links aroha's old account to the new one", r.err)
    got, lines = sees(1001, "aroha", "diary")
    ok("AROHA-DIARY" in got and "%s 1 1001 1001" % "-rw-------" in got, "aroha reads the diary, and it's shown as aroha's", got)
    os.unlink(a + "/diary")
    r = g4("restore", s, "diary", uid=1001)
    st = os.lstat(a + "/diary") if r.st == 0 else None
    ok(r.st == 0 and open(a + "/diary").read() == "AROHA-DIARY" and (st.st_uid, st.st_gid, stat.S_IMODE(st.st_mode)) == (1001, 1001, 0o600), "and gets it back as aroha's own", (r.st, r.err))
    os.unlink(a + "/diary")
    ok(g4("restore", s, "diary", "--user", "aroha").st == 0 and os.lstat(a + "/diary").st_uid == 1001, "so does an administrator for aroha")
    ok(g4("run").st == 0, "the next backup")
    got, lines = sees(1001, "aroha", "diary")
    ok(got.count("AROHA-DIARY") == 2, "both old and new ones are aroha's", got[:200])
    ok("AROHA" not in sees(1000, "aroha", "diary")[0], "and still not ben's")
    g4("link", "ben", "ben")
    ok(sees(1000, "ben", "plans")[0].count("BEN-PLANS") == 2, "linked too: ben has his")
    ok(g4("unlink", "aroha").st == 0 and sees(1001, "aroha", "diary")[0].count("AROHA-DIARY") == 1, "and a link can be undone")
    # the list of accounts lost
    with mounted(False):
        os.unlink("%s/%s/accounts" % (mac(), snaps()[-1]))
    ok("AROHA" in sees(1001, "aroha", "diary")[0] and "AROHA" not in sees(1000, "aroha", "diary")[0], "without a backup's list of accounts, its folders' owners say whose they are")


def t_names():
    a, b = fresh_homes(5)
    put(a + "/private/divorce lawyer.txt", b"z" * 9000, A, 0o600)
    g4("setup", new_disk(100))
    g4("run")
    s = snaps()[-1]
    with mounted(False):
        flip("%s/%s/home/aroha/private/divorce lawyer.txt" % (mac(), s), 5)
        flip("%s/%s/home/ben/Documents/folder 1/file 1.txt" % (mac(), s), 5)
    r = g4("verify", uid=B)
    ok("divorce" not in r.out + r.err and "file 1.txt" in r.out and "others 1\n" in r.out and r.st == 7, "verify tells ben of ben's, and that there's one more", r.out)
    ok("divorce" in g4("verify", uid=A).out, "and aroha of aroha's")
    ok("divorce" in g4("verify").out and "file 1.txt" in g4("verify").out, "an administrator is told both")
    att = ROOT + "/run/g4-backup/desktop/attention"
    ok(os.path.exists(att), "the desktop is told")
    ok(g4("run").st == 0 and not os.path.exists(att), "until the next backup has copied them again", os.path.exists(att) and open(att).read())
    put(a + "/private/divorce lawyer.txt", b"z", A, 0o600)
    put(ROOT + "/var/lib/g4linux/backup/problems", ("[sender] send_files failed to open \"%s/private/divorce\": x\nopendir \"%s/x\": y\n" % (a, b)).encode(), 0, 0o600)
    p = g4("problems", uid=B).out
    ok("divorce" not in p and b in p and "1 more" in p, "nor do the problems say more than how many", p)


# ---- a power cut, at any moment ----
class Logged:
    """An ext4 disk in a file whose every write is written down, in order (dm-log-writes), so that it can be made again as a
    power cut would have left it at any moment: all that was flushed by then, and any part of what wasn't yet."""
    def __init__(self, name, mb, opts=(), img=None):
        self.name, self.mb = "g4b%s%d" % (name, os.getpid()), mb
        self.img, self.log, self.base = img or T + "/%s.img" % name, T + "/%s.log" % name, T + "/%s.base" % name
        if not img:
            with open(self.img, "wb") as f:
                f.truncate(mb << 20)
            sh("mkfs.ext4", "-q", "-F", *opts, self.img)
        self.lo = self.ll = None

    def start(self):
        """From here on. The device's name"""
        sh("cp", "--sparse=always", self.img, self.base)
        with open(self.log, "wb") as f:
            f.truncate(4 << 30)
        self.lo = sh("losetup", "--show", "-f", self.img).strip()
        self.ll = sh("losetup", "--show", "-f", self.log).strip()
        sh("dmsetup", "create", self.name, "--table", "0 %d log-writes %s %s" % (os.path.getsize(self.img) // 512, self.lo, self.ll))
        return "/dev/mapper/" + self.name

    def mark(self, word):
        sh("dmsetup", "message", self.name, "0", "mark", word)

    def end(self):
        """Reads the log: [(sector, flags, where its data is, how long)]. Marks: {word: how many came before it}"""
        for _ in range(100):
            sh("dmsetup", "remove", self.name, check=False)
            if not os.path.exists("/dev/mapper/" + self.name):
                break
            time.sleep(.1)
        for x, f in ((self.ll, self.log), (self.lo, self.img)):
            detach(x, f)
        self.lo = self.ll = None
        self.writes, self.marks = [], {}
        with open(self.log, "rb") as f:
            magic, _, n, size = struct.unpack("<QQQI", f.read(28))
            assert magic == 0x6a736677736872, "not a log"
            at = size
            for _ in range(n):
                f.seek(at)
                sector, count, flags, length = struct.unpack("<QQQQ", f.read(32))
                if flags & 8:
                    self.marks[f.read(length).decode()] = len(self.writes)
                    at += size
                    continue
                at += size
                self.writes.append((sector * size, flags, at, 0 if flags & 4 else count * size))
                at += 0 if flags & 4 else count * size
        # (a write that says "flush" or "through to the disk" is one the rest wait for)
        self.stops = [i for i, w in enumerate(self.writes) if w[1] & 3]

    def after(self, k, out, some=0.5):
        """OUT: the disk after everything up to stop K, and some of what came after it but wasn't waited for"""
        sh("cp", "--sparse=always", self.base, out)
        last = self.stops[k] if k >= 0 else -1
        nxt = self.stops[k + 1] if k + 1 < len(self.stops) else len(self.writes)
        with open(self.log, "rb") as f, open(out, "r+b") as o:
            for i, (to, flags, at, n) in enumerate(self.writes[:nxt]):
                if n and (i <= last or rnd.random() < some):
                    f.seek(at)
                    o.seek(to)
                    o.write(f.read(n))
        return nxt

    def clear(self):
        for f in (self.img, self.log, self.base):
            if os.path.exists(f):
                os.unlink(f)


def log_writes_here():
    sh("modprobe", "dm-log-writes", check=False)
    if "log-writes" in sh("dmsetup", "targets"):
        return True
    print("SKIP  this kernel has no dm-log-writes")


def disk_as(img):
    """The backup disk is what's in this file now"""
    global loop
    end_disk()
    if img != IMG:
        sh("cp", "--sparse=always", img, IMG)
    loop = sh("losetup", "--show", "-f", IMG).strip()
    sh("dmsetup", "create", DM, "--table", table("linear"))
    settle()


def at_marks(log):
    """Just after each thing was said to be done, with nothing on the disk but what it had waited for: (the stop, 0, the word)"""
    return [(max([k for k, i in enumerate(log.stops) if i < m], default=-1), 0, w) for w, m in log.marks.items()]


def some_stops(log, n):
    """Some of the moments to cut the power at: the first, the last, and others between"""
    k = len(log.stops)
    return sorted({-1, k - 1, *rnd.sample(range(k), min(n, k))})


def t_powercut():
    """The power goes at any moment of choosing a disk, of a first backup, of the next, and of making room on a full disk"""
    global loop
    if not log_writes_here():
        return
    n = int(os.environ.get("G4B_CUTS", "12"))
    keep = T + "/etc-then"

    def mac_side(save):
        shutil.rmtree(keep if save else ROOT + "/etc/g4linux", ignore_errors=True)
        shutil.copytree(ROOT + "/etc/g4linux" if save else keep, keep if save else ROOT + "/etc/g4linux")
    # 1. setup, and the first backup: whatever was there, choosing the disk again puts it right
    a, b = fresh_homes(25)
    new_disk(90, opts=("-m", "0"))
    end_disk()

    def logged(do):
        """What DO does to the disk, every write of it"""
        global loop
        log = Logged("cut", 0, img=IMG)
        log.name = DM                  # (the name the disk has in all these tests)
        log.start()
        settle()
        try:
            do(log)
        finally:
            log.end()
        return log

    u = sh("blkid", "-p", "-o", "value", "-s", "UUID", IMG).strip()

    def first(log):
        r = g4("setup", u)
        log.mark("chosen")
        ok(r.st == 0 and g4("run").st == 0, "a disk chosen and a first backup, every write written down", r.err)
        log.mark("ran")
    log = logged(first)
    mac_side(True)
    bad = []
    cuts = at_marks(log) + [(k, rnd.random(), None) for k in some_stops(log, n)]
    for k, some, word in cuts:
        log.after(k, T + "/cut.now", some)
        for chosen in (True, False):
            shutil.rmtree(ROOT + "/etc/g4linux", ignore_errors=True)
            if chosen:
                mac_side(False)
            disk_as(T + "/cut.now")
            had = len(snaps()) if chosen else 0
            if word == "ran" and chosen and (had != 1 or g4("verify").st):
                bad.append((k, "said to be made, and isn't", had))
            r = g4("run") if chosen else None
            if not chosen or r.st:
                s = g4("setup", u)
                r = g4("run")
                if s.st or r.st:
                    bad.append((k, chosen, s.st, s.err, r.st, r.err))
                    continue
            v = g4("verify", "--all")
            if v.st or len(snaps()) <= had:
                bad.append((k, chosen, "verify", v.out[-300:], snaps()))
            with mounted():
                d = differ(look(a), look("%s/%s/home/aroha" % (mac(), snaps()[-1])), SKIP)
                if d:
                    bad.append((k, chosen, d[:2]))
    ok(not bad, "the power cut at %d moments of %d in it: the disk can be chosen again, and the next backup is whole" % (len(cuts), len(log.stops)), bad[:3])
    end_disk()
    # 2. more backups, until the oldest have to go; then one removed
    fresh_homes(25)
    new_disk(90, opts=("-m", "0"))
    u = uuid()
    g4("setup", u)
    for i in range(2):
        put(a + "/Pictures/vid", rnd.randbytes(18 << 20))
        g4("run")
    names, was = snaps(), {}
    with mounted():
        for s in names:
            was[s] = look("%s/%s/home" % (mac(), s), times=True)
    end_disk()
    homes = []

    def more(log):
        for i in range(3):
            put(a + "/Pictures/vid", rnd.randbytes(18 << 20))
            put(a + "/Documents/day.txt", b"day %d" % i)
            r = g4("run")
            if not ok(r.st == 0, "another backup, on a disk that's getting full", r.err):
                return
            now = snaps()
            with mounted():
                was[now[-1]] = look("%s/%s/home" % (mac(), now[-1]), times=True)
            log.mark("made%d" % i)
            homes.append(now)
        g4("remove", snaps()[0])
        homes.append(snaps())
        log.mark("removed")
    log = logged(more)
    ok(homes and names[0] not in homes[-1], "the oldest had to go", homes)
    states = [(-1, names)] + [(log.marks[m], l) for m, l in zip(("made0", "made1", "made2", "removed"), homes)]
    cuts, bad = at_marks(log) + [(k, rnd.random(), None) for k in some_stops(log, n * 2)], []

    def plain(l):
        return {k: {x: y for x, y in v.items() if x != "with"} for k, v in l.items()}
    for k, some, word in cuts:
        log.after(k, T + "/cut.now", some)
        disk_as(T + "/cut.now")
        here = snaps()
        # what was there when a backup, or a deletion, was said to be done is there, but for what the next one deletes
        at = max(i for i, (m, l) in enumerate(states) if m <= (log.marks[word] if word else log.stops[k] if k >= 0 else -1))
        stay = set(states[at][1]) & set(states[min(at + 1, len(states) - 1)][1])
        if stay - set(here):
            bad.append((k, "lost", sorted(stay - set(here)), here))
        v = g4("verify", "--all")
        if v.st or not here:
            bad.append((k, "verify", v.st, v.out[-300:], v.err, here))
        with mounted():
            for s in here:
                d = differ(plain(was[s]), plain(look("%s/%s/home" % (mac(), s)))) if s in was else "not one that was ever finished"
                if d:
                    bad.append((k, s, d[:2]))
        r = g4("run")
        if r.st:
            bad.append((k, "next", r.st, r.err))
            continue
        with mounted():
            left = [x for x in os.listdir(mac()) if x[0] == "."]
            d = differ(look(a), look("%s/%s/home/aroha" % (mac(), snaps()[-1])), SKIP)
            if d or left:
                bad.append((k, "next isn't exact", d[:2], left))
        end_disk()
        f = subprocess.run(["e2fsck", "-fn", IMG], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if f.returncode:
            bad.append((k, "e2fsck", f.stdout[-300:]))
    ok(not bad, "the power cut at %d moments of %d: every backup there is whole, none that was finished is lost, and the next one is exact" % (len(cuts), len(log.stops)), bad[:3])
    log.clear()
    os.unlink(T + "/cut.now")


def children(pid):
    """What a g4-backup has started, and what that has"""
    try:
        kids = [int(x) for x in open("/proc/%d/task/%d/children" % (pid, pid)).read().split()]
    except OSError:
        kids = []
    return kids + [y for x in kids for y in children(x)]


def signal_all(pids, sig):
    for p in pids:
        try:
            os.kill(p, sig)
        except OSError:
            pass


def held_up(*a, uid=A, at=".g4-restore-"):
    """A restore that's stopped as soon as it has begun to copy. (its process, what to let go)"""
    home = HOMES + "/aroha"
    p = subprocess.Popen([ENGINE, "restore", *a], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                         env={"PATH": os.environ["PATH"], "PKEXEC_UID": str(uid), "ASAN_OPTIONS": "detect_leaks=0"})
    end = time.time() + 60
    while time.time() < end and p.poll() is None:
        kids = children(p.pid)
        if kids and any(n.startswith(at) for n in os.listdir(home)):
            signal_all(kids, signal.SIGSTOP)
            time.sleep(.1)
            kids = children(p.pid)
            signal_all(kids, signal.SIGSTOP)
            return p, kids
    raise SystemExit("the restore wasn't caught: %s" % (p.communicate(),))


def some_of(kids, folder, n=5):
    """Lets a restore that's held up go on until N files of FOLDER are copied, and holds it up again"""
    home, end = HOMES + "/aroha", time.time() + 60
    while time.time() < end:
        for x in os.listdir(home):
            at = "%s/%s/%s" % (home, x, folder)
            if x.startswith(".g4-restore-") and os.path.isdir(at) and len([f for f in os.listdir(at) if f[0] != "."]) >= n:
                return
        signal_all(kids, signal.SIGCONT)
        time.sleep(.005)
        signal_all(kids, signal.SIGSTOP)
    raise SystemExit("nothing was copied")


def caught(file, at_least, **how):
    """A backup that's stopped where it stands as soon as so much of FILE, in one home folder, is copied. (its process, all of rsync's, how much there is)"""
    p = subprocess.Popen([ENGINE, "run"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                         **(how or {"env": {"PATH": os.environ["PATH"], "ASAN_OPTIONS": "detect_leaks=0"}}))
    where, name = os.path.split(file)
    end = time.time() + 120
    while time.time() < end and p.poll() is None:
        kids = children(p.pid)
        for x in kids:               # (the disk is mounted where only they can see it; the halves that write are in the new folder)
            try:
                top = "/proc/%d/cwd" % x
                if "/.try-" not in os.readlink(top):
                    continue
                d = top + "/" + where
                for n in os.listdir(d):
                    if n.startswith("." + name + ".") and os.lstat(d + "/" + n).st_blocks * 512 >= at_least:
                        signal_all(kids, signal.SIGSTOP)
                        return p, kids, os.lstat(d + "/" + n).st_blocks * 512
            except OSError:
                pass
        time.sleep(.003)
    raise SystemExit("the backup wasn't caught: %s" % (p.communicate(),))


def writer(kids, name):
    """The one of these that has a file with NAME open is killed, and the others go on"""
    for x in kids:
        if any(name in os.readlink("/proc/%d/fd/%s" % (x, f)) for f in os.listdir("/proc/%d/fd" % x)):
            os.kill(x, signal.SIGKILL)
    signal_all(kids, signal.SIGCONT)


def t_silent():
    """Half of rsync is gone without a word: is the disk full, or is something wrong?"""
    a, b = fresh_homes(5)
    g4("setup", new_disk(260, opts=("-m", "0")))
    for i in range(30):
        put("%s/Old/%d.raw" % (a, i), rnd.randbytes(2 << 20))
    g4("run")
    first = snaps()[0]
    shutil.rmtree(a + "/Old")
    # there's room: it's a fault, it's said, and nothing's called a backup or deleted
    put(a + "/Pictures/vid", rnd.randbytes(50 << 20))
    p, kids, n = caught("Pictures/vid", 1 << 20)
    writer(kids, "/.vid.")
    out, err = p.communicate(timeout=60)
    ok(p.returncode == 1 and "rsync stopped with status" in err and snaps() == [first] and state()["result"] == "failed" and "rsync stopped" in state()["message"],
       "rsync's writing half is killed: the backup failed, and it's said", (p.returncode, err, snaps()))
    r = g4("run")
    ok(r.st == 0 and len(snaps()) == 2 and g4("verify", "--all").st == 0, "the next one is made and is whole", (r.st, r.err))
    same_as_backup(a, "aroha", snaps()[-1], "and exact")
    # there isn't: it goes the way of any full disk
    for i in range(2):
        put(a + "/Pictures/vid", rnd.randbytes(50 << 20))
        g4("run")
    ok(snaps()[0] == first and len(snaps()) == 4, "(a disk that's nearly full)", snaps())
    put(a + "/Pictures/vid", rnd.randbytes(50 << 20))
    p, kids, n = caught("Pictures/vid", 1 << 20)
    writer(kids, "/.vid.")
    out, err = p.communicate(timeout=120)
    ok(p.returncode == 0 and first not in snaps() and len(snaps()) == 4 and state()["result"] == "ok", "the same without room for the rest: room is made, and the backup too", (p.returncode, err, snaps()))
    same_as_backup(a, "aroha", snaps()[-1], "and it's exact")
    # what was half copied when the power went is in nobody's way: no backup is deleted for it
    a, b = fresh_homes(5)
    g4("setup", new_disk(260, opts=("-m", "0")))
    for i in range(30):
        put("%s/Old/%d.raw" % (a, i), rnd.randbytes(2 << 20))
    g4("run")
    shutil.rmtree(a + "/Old")
    g4("run")
    was = snaps()
    put(a + "/Pictures/vid", rnd.randbytes(120 << 20))
    p, kids, n = caught("Pictures/vid", 90 << 20)
    signal_all([p.pid] + kids, signal.SIGKILL)
    p.communicate()
    time.sleep(1)
    with mounted():
        half = [x for d, _, fs in os.walk(mac()) for x in fs if x.startswith(".vid.")]
    ok(len(half) == 1 and snaps() == was, "(a backup cut short with %d MB of a file copied)" % (n >> 20), half)
    r = g4("run")
    ok(r.st == 0 and snaps()[:-1] == was and len(snaps()) == 3, "there's room without what was half copied: no backup is deleted for it", (r.st, r.err, was, snaps()))
    same_as_backup(a, "aroha", snaps()[-1], "and the new one is exact")
    with mounted():
        ok(not [x for x in os.listdir(mac()) if x[0] == "."], "nothing half done is left", os.listdir(mac()))


def t_inuse():
    """The oldest backup is being restored from when a full disk needs its room"""
    a, b = fresh_homes(5)
    g4("setup", new_disk(260, opts=("-m", "0")))
    for i in range(30):
        put("%s/Old/%d.raw" % (a, i), rnd.randbytes(2 << 20))
    g4("run")
    first = snaps()[0]
    os.chown(a + "/Old", A, A)
    was = {k: v["sha"] for k, v in look(a + "/Old").items() if "sha" in v}
    shutil.rmtree(a + "/Old")
    for i in range(3):
        put(a + "/Pictures/vid", rnd.randbytes(50 << 20))
        g4("run")
    ok(snaps()[0] == first and len(snaps()) == 4, "(a disk that's nearly full)", snaps())
    put(a + "/Pictures/vid", rnd.randbytes(50 << 20))
    p, kids = held_up(first, "Old")
    r = g4("remove", first)
    ok(r.st == 4 and "restored" in r.err and first in snaps(), "asked to delete the backup that's being restored from: not now, and why", (r.st, r.err))
    q = subprocess.Popen([ENGINE, "run"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env={"PATH": os.environ["PATH"], "ASAN_OPTIONS": "detect_leaks=0"})
    end = time.time() + 40
    while time.time() < end and q.poll() is None and state().get("now-state") != "making-room":
        time.sleep(.2)
    time.sleep(4)
    ok(first in snaps(), "a full disk's next backup doesn't delete the one that's being restored from", snaps())
    signal_all(kids, signal.SIGCONT)
    out, err = p.communicate(timeout=60)
    got = {k: v["sha"] for k, v in look(a + "/Old").items() if "sha" in v} if os.path.isdir(a + "/Old") else {}
    ok(p.returncode == 0 and got == was, "all of it comes back", (p.returncode, len(got), len(was), err[-400:]))
    out, err = q.communicate(timeout=120)
    ok(q.returncode == 0 and first not in snaps() and state()["result"] == "ok", "then there's room, and the backup is made", (q.returncode, err[-300:], snaps()))
    # stopped while it waits
    first = snaps()[0]
    with mounted():
        some = [x for x in look("%s/%s/home/aroha" % (mac(), first), content=False) if x.startswith(b"Pictures/vid")]
        v = os.statvfs(MNT)
    put(a + "/Pictures/vid", rnd.randbytes(v.f_bavail * v.f_frsize + (20 << 20)))
    ok(some, "(something to restore)")
    p, kids = held_up(first, "Pictures", "--keep-both")
    q = subprocess.Popen([ENGINE, "run"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env={"PATH": os.environ["PATH"], "ASAN_OPTIONS": "detect_leaks=0"})
    end = time.time() + 40
    while time.time() < end and q.poll() is None and state().get("now-state") != "making-room":
        time.sleep(.2)
    time.sleep(3)
    ok(g4("stop").st == 0, "a backup that's waiting for a restore can be stopped")
    out, err = q.communicate(timeout=60)
    ok(q.returncode == 3 and "stopped" in err and first in snaps(), "and says that it was", (q.returncode, err[-300:]))
    signal_all(kids, signal.SIGCONT)
    p.communicate(timeout=60)
    ok(p.returncode == 0, "and the restore goes on", p.returncode)


def one_piece(path):
    """Is it all of one writing? (each block says which)"""
    with open(path, "rb") as f:
        seen = set()
        while b := f.read(1 << 16):
            seen.add(b[:8])
    return len(seen) == 1, seen


def t_rewritten():
    """Files written to while they're being copied"""
    a, b = fresh_homes(10, big=20)
    g4("setup", new_disk(900))
    db, busy, n = a + "/Documents/database", a + "/Documents/log", 640      # (40 MB)
    put(db, b"00000001" * 8192 * n)
    p = racer("rewrite", db, str(n), "once", uid=A)
    r = g4("run")
    wrote = p.communicate()[0]
    s = snaps()[-1]
    with mounted():
        whole, seen = one_piece("%s/%s/home/aroha/Documents/database" % (mac(), s))
        same = open("%s/%s/home/aroha/Documents/database" % (mac(), s), "rb").read(8)
    ok("wrote 2" in wrote and r.st == 0, "(a file written over as it was read)", (wrote, r.err))
    ok(whole and same == b"00000002", "its copy is all of one writing, the last", seen)
    ok(g4("verify").st == 0 and state()["problems"] == "0", "checked, and nothing to complain of", g4("problems").out)
    same_as_backup(a, "aroha", s, "all the rest is exact")
    # one with another name, too
    two, too = "Documents/two names", "Pictures/its other name"
    put(a + "/" + two, b"00000001" * 8192 * n)
    os.link(a + "/" + two, a + "/" + too)
    p = racer("rewrite", a + "/" + two, str(n), "once", uid=A)
    r = g4("run")
    wrote = p.communicate()[0]
    s = snaps()[-1]
    with mounted():
        at = "%s/%s/home/aroha/" % (mac(), s)
        got = [(one_piece(at + x)[0], open(at + x, "rb").read(8), os.stat(at + x).st_ino) for x in (two, too)]
    ok("wrote 2" in wrote and r.st == 0 and got[0] == got[1] and got[0][:2] == (True, b"00000002"), "a file with two names, written over as it was read: whole, by both of them, and still one file", got)
    ok(g4("verify").st == 0 and state()["problems"] == "0", "and nothing to complain of", g4("problems").out)
    same_as_backup(a, "aroha", s, "and the rest is exact")
    # one that never stops changing
    put(busy, b"00000001" * 8192 * 64)
    p = racer("rewrite", busy, "64", "always", uid=A)
    t = time.time()
    r = g4("run")
    took = time.time() - t
    p.kill()
    p.communicate()
    ok(r.st == 0 and took < 60 and len(snaps()) == 3, "one that never stops changing doesn't hold the backup up, or fail it", (r.st, took, r.err))
    ok(g4("verify").st == 0, "it's checked all the same")
    with mounted():
        d = differ(look(a), look("%s/%s/home/aroha" % (mac(), snaps()[-1])), SKIP + (b"Documents/log",))
        ok(not d, "and the rest is exact", d[:3])
    # deleted right after it's been copied
    put(db, b"00000003" * 8192 * n)
    p = subprocess.Popen(["strace", "-f", "-qq", "-o", "/dev/null", "-e", "inject=syncfs:delay_enter=3000000:when=1", ENGINE, "run"],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env={"PATH": os.environ["PATH"], "ASAN_OPTIONS": "detect_leaks=0"})
    end = time.time() + 60
    while time.time() < end and p.poll() is None and state().get("now-state") != "checking":
        time.sleep(.1)
    os.unlink(db)
    err = p.communicate(timeout=120)[1]
    with mounted():
        kept = "%s/%s/home/aroha/Documents/database" % (mac(), snaps()[-1])
        ok(p.returncode == 0 and os.path.exists(kept) and one_piece(kept)[0], "one deleted since it was copied: it's in the backup, whole", (p.returncode, err))
    ok(state()["problems"] == "0", "and that isn't a problem", g4("problems").out)


def small_home(mb, name="small", opts=("-m", "0")):
    """Aroha's home folder on a disk of its own, of so many MB. How to undo it"""
    a, img = HOMES + "/aroha", T + "/%s.img" % name
    with open(img, "wb") as f:
        f.truncate(mb << 20)
    sh("mkfs.ext4", "-q", "-F", *opts, img)
    sh("mount", "-o", "loop", img, T + "/new", check=False) if os.path.isdir(T + "/new") else (os.makedirs(T + "/new"), sh("mount", "-o", "loop", img, T + "/new"))
    sh("cp", "-a", a + "/.", T + "/new/")
    shutil.rmtree(T + "/new/lost+found")
    sh("umount", T + "/new")
    sh("mount", "-o", "loop", img, a)

    def undo():
        sh("umount", a)
        os.unlink(img)
    return undo


def watched(*a):
    """Runs the engine. (its result, seconds, the most memory it and rsync had at once in MB, each one's own most, how it ran)"""
    t = time.time()
    p = subprocess.Popen([ENGINE, *a], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env={"PATH": os.environ["PATH"], "ASAN_OPTIONS": "detect_leaks=0"})
    most, each, ran = 0, {}, set()
    while p.poll() is None:
        now = 0
        for x in [p.pid, *children(p.pid)]:
            try:
                kb = {l.split(":")[0]: int(l.split()[1]) for l in open("/proc/%d/smaps_rollup" % x) if l.endswith("kB\n")}
                name = open("/proc/%d/comm" % x).read().strip()
                if time.time() - t > .5:         # (it lowers its priority first of all, but has to have started for that)
                    io = sh("ionice", "-p", str(x), check=False).strip()
                    if "No such process" not in io:      # (ended since)
                        ran.add((name, os.getpriority(os.PRIO_PROCESS, x), io))
            except (OSError, ValueError):
                continue
            now += kb.get("Pss", 0)
            each[name, x] = max(each.get((name, x), 0), kb.get("Pss", 0))
        most = max(most, now)
        time.sleep(.2)
    p.communicate()
    return p.returncode, time.time() - t, most / 1024, sorted(("%s %.0f" % (k[0], v / 1024) for k, v in each.items()), reverse=True), ran


def t_many():
    """A great many small files (G4B_MANY: 300000, say), and the memory that takes; how gently it runs"""
    n = int(os.environ.get("G4B_MANY", "6000"))
    a, b = fresh_homes(3)
    size = 200 + n // 350
    small = ("-m", "0", "-b", "1024", "-N", str(n * 5 // 4 + 5000))
    undo = small_home(size, opts=small)
    try:
        for i in range(n // 100):
            d = "%s/Mail/%02d/folder %05d" % (a, i % 50, i)
            os.makedirs(d)
            for k in range(100):
                with open("%s/message %07d.eml" % (d, i * 100 + k), "wb") as f:
                    f.write(b"%d %d\n" % (i, k) * (10 + k % 30))
        g4("setup", new_disk(size + 100, opts=small))
        for word, auto in (("the first", False), ("the next, with nothing new", True)):
            r, took, most, each, ran = watched("run", *(["--auto"] if auto else []))
            ok(r == 0 and most < 60 + n * 120 / (1 << 20), "%d files, %s: %.0f s, %.0f MB at most (%s)" % (n, word, took, most, ", ".join(each[:5])))
            if auto:
                ok(ran and all(nice == 19 and io.startswith("idle") for _, nice, io in ran), "by itself: at the lowest priority, for the disk too", ran)
            else:
                ok(ran and all(nice == 10 and io.endswith("prio 7") for _, nice, io in ran), "asked for: after all else, but not waiting for it", ran)
            clock(2 * 86400)
        ok(g4("verify").st == 0 and len(snaps()) == 2, "both are there, and checked")
    finally:
        clock(0)
        undo()


def t_speed():
    """One big file (G4B_BIG, in MB): how long, and how much of the processor's time"""
    mb = int(os.environ.get("G4B_BIG", "200"))
    a, b = fresh_homes(3)
    g4("setup", new_disk(mb * 3 // 2 + 60))
    with open(a + "/Film.mkv", "wb") as f:
        for i in range(mb):
            f.write(rnd.randbytes(1 << 20))
    os.chown(a + "/Film.mkv", A, A)
    os.sync()
    for word in ("%d MB, the first time" % mb, "and with nothing new"):
        was, t = resource.getrusage(resource.RUSAGE_CHILDREN), time.time()
        r = g4("run")
        now, took = resource.getrusage(resource.RUSAGE_CHILDREN), time.time() - t
        ok(r.st == 0, "%s: %.1f s, %.1f of them the processor's" % (word, took, now.ru_utime + now.ru_stime - was.ru_utime - was.ru_stime), r.err)
    t = time.time()
    ok(g4("restore", snaps()[-1], "Film.mkv", "--to", a + "/Documents", uid=A).st == 0, "back again: %.1f s" % (time.time() - t))


def t_roomhere():
    """The Mac's own disk hasn't room for what's to be restored"""
    a, b = fresh_homes(5)
    g4("setup", new_disk(200))
    for i in range(10):
        put("%s/Big/%d.raw" % (a, i), rnd.randbytes(4 << 20))
    os.chown(a + "/Big", A, A)
    g4("run")
    s = snaps()[-1]
    shutil.rmtree(a + "/Big")
    undo = small_home(80)
    try:
        for i in range(12):
            put("%s/New/%d.raw" % (a, i), rnd.randbytes(4 << 20))
        os.chown(a + "/New", A, A)
        put(a + "/Documents/folder 1/file 1.txt", b"newer")
        was, v = look(a), os.statvfs(a)
        for how in ((".", "--merge"), ("Big",), ("Big", "--to", a + "/New")):
            r = g4("restore", s, *how, uid=A)
            now = os.statvfs(a)
            ok(r.st == 8 and "room" in r.err and not differ(was, look(a)) and v.f_bavail - now.f_bavail < 64,
               "no room for it (%s): said before anything's touched" % " ".join(x if x[0] != "/" else "FOLDER" for x in how), (r.st, r.err, differ(was, look(a))[:3], v.f_bavail, now.f_bavail))
        r = g4("restore", s, "Documents/folder 1/file 1.txt", "--replace", uid=A)
        ok(r.st == 0, "a small file still comes back", r.err)
        shutil.rmtree(a + "/New")
        r = g4("restore", s, ".", "--merge", uid=A)
        ok(r.st == 0 and len(os.listdir(a + "/Big")) == 10, "and with room made, all of it", r.err)
        # what's here already isn't counted: there's room for none of it twice
        for i in range(5):
            put("%s/New/%d.raw" % (a, i), rnd.randbytes(4 << 20))
        os.unlink(a + "/Big/3.raw")
        r = g4("restore", s, ".", "--merge", uid=A)
        ok(r.st == 0 and os.path.exists(a + "/Big/3.raw"), "what's here and hasn't changed needs none", (r.st, r.err))
    finally:
        undo()


def second_disk(img):
    """A disk beside the backup disk. Its device, and how to undo it"""
    lo, name = sh("losetup", "--show", "-f", img).strip(), "g4btwo" + DM[8:]
    sh("dmsetup", "create", name, "--table", "0 %d linear %s 0" % (os.path.getsize(img) // 512, lo))
    dev = "/dev/mapper/" + name
    sh("udevadm", "trigger", "--action=change", "--name-match=" + os.path.realpath(dev), check=False)
    sh("udevadm", "settle", check=False)

    def undo():
        for _ in range(50):
            sh("dmsetup", "remove", name, check=False)
            if not os.path.exists(dev):
                break
            time.sleep(.1)
        sh("losetup", "-d", lo)
    return dev, undo


def digest(path):
    sh("sync")
    return hashlib.sha256(open(path, "rb").read()).digest()


def t_twins():
    """Two disks with the same name, and two that say they're the same disk"""
    a, b = fresh_homes(5)
    other = T + "/two.img"
    with open(other, "wb") as f:
        f.truncate(60 << 20)
    sh("mkfs.ext4", "-q", "-F", "-L", "Spare Disk", other)
    u = new_disk(60)
    dev, undo = second_disk(other)
    try:
        was = digest(other)
        v = sh("blkid", "-p", "-o", "value", "-s", "UUID", other).strip()
        d = {x["disk"]: x for x in [dict(l.split("=", 1) for l in e.strip().split("\n") if "=" in l) for e in g4("disks").out.split("\n\n")] if x}
        ok(d[u]["label"] == d[v]["label"] == "Spare Disk" and d[u]["ident"] != d[v]["ident"], "two disks called Spare Disk", [d.get(u), d.get(v)])
        ok(g4("setup", u).st == 0 and g4("run").st == 0 and snaps(), "the one that was chosen gets the backups")
        ok(digest(other) == was, "and not a byte of the other has changed")
    finally:
        undo()
    end_disk()
    shutil.copy(IMG, other)
    disk_as(IMG)
    dev, undo = second_disk(other)
    try:
        was = digest(IMG), digest(other)
        s = None
        for what in (("run",), ("restore", "x", "Documents"), ("list",), ("setup", u), ("verify",)):
            if what[0] == "restore":
                what = ("restore", "000001_2026-12-22_10-00-00", "Documents")
            r = g4(*what, uid=A if what[0] == "restore" else None)
            ok(r.st and "copies of each other" in r.err, "a disk and an exact copy of it: %s asks for one to be unplugged" % what[0], (r.st, r.err))
        ok((digest(IMG), digest(other)) == was, "and neither has changed")
    finally:
        undo()
    settle()
    ok(g4("run").st == 0 and len(snaps()) == 2, "with one unplugged, it goes on", snaps())
    os.unlink(other)


def t_swapmount():
    """The disk that was chosen is changed for another just before it's mounted"""
    fresh_homes(2)
    new_disk(60, opts=("-L", "SECOND"))
    end_disk()
    os.rename(IMG, IMG + ".second")
    u = new_disk(60, opts=("-L", "FIRST"))
    node = os.path.realpath(DEV)

    def swapped(*cmd):
        # (its first mount is of nothing: it makes its mounts its own. By then it has found the disk)
        p = subprocess.Popen(["strace", "-f", "-qq", "-o", "/dev/null", "-e", "inject=mount:delay_enter=6000000:when=1", ENGINE, *cmd],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env={"PATH": os.environ["PATH"], "ASAN_OPTIONS": "detect_leaks=0"})
        time.sleep(3)
        os.rename(IMG, IMG + ".first")
        os.rename(IMG + ".second", IMG)
        plug()
        err = p.communicate()[1]
        same = os.path.realpath(DEV) == node
        with mounted() as m:
            there = os.listdir(m)
        os.rename(IMG, IMG + ".second")
        os.rename(IMG + ".first", IMG)
        plug()
        return p.returncode, err, there, same
    st, err, there, same = swapped("setup", u)
    ok(same, "(another disk had its name)")
    ok(st and there == ["lost+found"], "changed for another as it was being chosen: nothing's written on the other", (st, err, there))
    ok(g4("setup", u).st == 0, "the one that was chosen can still be")
    st, err, there, same = swapped("run")
    ok(st == 5 and there == ["lost+found"], "nor when a backup begins", (st, err, there))
    ok(g4("run").st == 0, "which is made once its disk is back")
    os.unlink(IMG + ".second")


def t_longpath():
    """Folders in folders, further down than any path can say (4096 characters)"""
    a, b = fresh_homes(5)
    put(a + "/deep/at the top.txt", b"top")
    fd = os.open(a + "/deep", os.O_RDONLY | os.O_DIRECTORY)
    for i in range(60):
        n = "%03d" % i + "d" * 97
        os.mkdir(n, dir_fd=fd)
        nxt = os.open(n, os.O_RDONLY | os.O_DIRECTORY, dir_fd=fd)
        f = os.open("file.txt", os.O_WRONLY | os.O_CREAT, 0o644, dir_fd=nxt)
        os.write(f, b"level %d" % i)
        for x in (nxt, f):
            os.fchown(x, A, A)
        os.close(f)
        os.close(fd)
        fd = nxt
    os.close(fd)
    os.chown(a + "/deep", A, A)
    g4("setup", new_disk(100))
    r = g4("run")
    p = g4("problems").out
    ok(r.st == 0 and snaps(), "the backup is made", (r.st, r.err))
    lines = [l for l in p.splitlines() if "ddd" in l]
    ok(int(state()["problems"]) > 0 and lines and all("too many folders deep" in l or "too long" in l for l in lines), "and says that some of it is too deep to copy", [l[:60] + " ... " + l[-90:] for l in lines][:5])
    ok(max(len(l) for l in p.splitlines()) < 900, "in lines that can be read, with the reason at the end", [len(l) for l in p.splitlines()])
    s = snaps()[-1]
    with mounted():
        got = subprocess.run("find '%s/%s/home/aroha/deep' -name file.txt | wc -l" % (mac(), s), shell=True, stdout=subprocess.PIPE, text=True).stdout
        d = differ({k: v for k, v in look(b).items()}, look("%s/%s/home/ben" % (mac(), s)), SKIP)
    ok(int(got) >= 35, "all that can be named is in it", got)
    ok(not d and g4("verify").st == 0, "and everybody else's is whole", d[:3])
    subprocess.run(["rm", "-rf", a + "/deep"])
    r = g4("restore", s, "deep", uid=A)
    ok(r.st in (0, 10) and os.path.exists(a + "/deep/at the top.txt"), "it comes back as far as it goes", (r.st, r.err[-300:]))
    ok(g4("run").st == 0, "and the next backup is as ever")


def t_oldclock():
    """A backup made in 1970, by a Mac with a flat clock battery; the clock put right; the disk away"""
    a, b = fresh_homes(3)
    g4("setup", new_disk(60))
    clock(-int(time.time()) + 86400 * 10)
    g4("run")
    clock(0)
    end_disk()
    g4("run", "--auto")
    att = ROOT + "/run/g4-backup/desktop/attention"
    t = open(att).read() if os.path.exists(att) else ""
    ok("clock" in t and not re.search(r"\d{3,} days", t), "it doesn't say it was twenty thousand days ago", t)
    clock(12 * 86400)
    disk_as(IMG)
    g4("run")
    clock(24 * 86400)
    end_disk()
    g4("run", "--auto")
    ok("12 days" in open(att).read(), "but it does say twelve", open(att).read())


def t_starting():
    """The Mac has only just been started: its desktop comes first"""
    fresh_homes(5)
    u = new_disk(60)
    up = ROOT + "/uptime"
    open(up, "w").write("60 1\n")
    g4("plugged", os.path.realpath(DEV))
    time.sleep(4)
    ok(os.path.exists(ROOT + "/run/g4-backup/desktop/offer"), "a disk to choose is offered at once")
    g4("setup", u)
    ok(g4("run", "--auto").st == 0 and not snaps(), "a backup that's due doesn't begin while the Mac starts")
    open(up, "w").write("297 1\n")
    t = time.time()
    ok(g4("plugged", os.path.realpath(DEV)).st == 0 and time.time() - t < 1.5, "the disk was there already: nobody waits for that either")
    time.sleep(6)
    ok(not snaps(), "it's left for later")
    open(up, "w").write("301 1\n")
    for _ in range(40):
        if snaps():
            break
        time.sleep(.5)
    ok(len(snaps()) == 1, "and then it's made")
    os.unlink(up)


def t_blankserial():
    """Macs whose serial number is blank (a logic board from the spares shelf) aren't all the same Mac"""
    fresh_homes(3)
    u = new_disk(60)
    os.makedirs(ROOT + "/proc/device-tree")
    for n, blank in enumerate((b"\0" * 24, b"        \0", b"0000000000\0")):
        folders = []
        for machine in (b"%032x\n" % rnd.getrandbits(128), b"%032x\n" % rnd.getrandbits(128)):
            put(ROOT + "/proc/device-tree/serial-number", blank, 0)
            put(ROOT + "/etc/machine-id", machine, 0)
            folders.append(g4("setup", u).out.split("\n")[0].split())
        ok([f[0] for f in folders] == ["new", "new"] and folders[0][1] != folders[1][1], "a serial number of %r is nobody's" % blank, folders)
    put(ROOT + "/proc/device-tree/serial-number", b"W8435TESTQHJ\0\0\0", 0)
    x = g4("setup", u).out.split("\n")[0].split()
    put(ROOT + "/etc/machine-id", b"%032x\n" % rnd.getrandbits(128), 0)
    y = g4("setup", u).out.split("\n")[0].split()
    ok(x[0] == "new" and y == ["found", x[1]], "a real one is this Mac's, after a clean install too", (x, y))


def t_samedisk():
    """Somebody's home folder is on the disk that's chosen"""
    a, b = fresh_homes(3)
    u = new_disk(120)
    os.makedirs(T + "/new", exist_ok=True)
    sh("mount", DEV, T + "/new")
    sh("cp", "-a", b + "/.", T + "/new/")
    sh("umount", T + "/new")
    sh("mount", DEV, b)
    try:
        r = g4("setup", u)
        ok(r.st and "another" in r.err and "G4 Linux Backups" not in os.listdir(b), "it can't keep the backups of what's on it", (r.st, r.err))
        d = [x for x in g4("disks").out.split("\n\n") if "device=%s\n" % os.path.realpath(DEV) in x]
        ok(d and "usable=0" in d[0] and "home folder" in d[0], "and isn't offered", d)
    finally:
        sh("umount", b)


def t_halfmade():
    """The power went as a disk was being chosen: its folder is there, with nothing in it"""
    fresh_homes(2)
    for how in ("empty", "no words", "half the words"):
        u = new_disk(60)
        with mounted(False) as m:
            os.mkdir(m + "/G4 Linux Backups", 0o700)
            if how != "empty":
                put(m + "/G4 Linux Backups/format", b"" if how == "no words" else b"g4-ba", 0)
        r = g4("setup", u)
        ok(r.st == 0 and g4("run").st == 0, "it can be chosen all the same (%s)" % how, (r.st, r.err))
    u = new_disk(60)
    with mounted(False) as m:
        os.mkdir(m + "/G4 Linux Backups", 0o700)
        os.chown(m + "/G4 Linux Backups", B, B)
    ok(g4("setup", u).st, "but not if the folder is somebody's")


NOTE = b"Restoring Isn't Finished.txt"        # (in the home folder for as long as it's true)


def t_pulledrestore():
    """The disk pulled out while files are being restored"""
    a, b = fresh_homes(30, big=40)
    g4("setup", new_disk(300))
    g4("run")
    s = snaps()[-1]
    good = {k: v.get("sha") for k, v in look(a).items() if "sha" in v}
    cut, bad = 0, []
    n = int(os.environ.get("G4B_UNPLUGS", "12"))
    for i in range(4 * n):
        if i >= n and cut > 1:
            n = i                      # (on a busy machine most have ended before the disk has gone)
            break
        newer = {}
        for k in range(12):
            f = "Pictures/%d.raw" % rnd.randrange(40)
            put(a + "/" + f, rnd.randbytes(1 << 20))
            newer[os.fsencode(f)] = hashlib.sha256(b"0:" + open(a + "/" + f, "rb").read()).digest()
        how = rnd.choice((["Pictures", "--replace"], [".", "--merge"], ["Pictures", "--keep-both"], ["Pictures/%d.raw" % rnd.randrange(40), "--replace"]))
        before = {k: v["sha"] for k, v in look(a).items() if "sha" in v}
        plug()                         # (nothing of it in memory)
        p = subprocess.Popen([ENGINE, "restore", s, *how], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                             env={"PATH": os.environ["PATH"], "PKEXEC_UID": str(A), "ASAN_OPTIONS": "detect_leaks=0"})
        time.sleep(rnd.random() * rnd.choice((.1, .3, .8)))
        unplug()
        try:
            out, err = p.communicate(timeout=60)
        except subprocess.TimeoutExpired:
            p.kill()
            out, err = "", "HUNG"
        now = {k: v["sha"] for k, v in look(a).items() if "sha" in v}
        all_ = set(now.values())
        # nothing that was here is gone, and nothing is half there
        lost = [k for k, v in before.items() if v not in all_]
        half = [k for k, v in now.items() if v not in before.values() and v not in good.values() and not k.startswith(b".local/share/Trash/info") and k != NOTE]
        gone = [k for k in before if k not in now and not k.startswith(b".g4-restore")]
        left = [x for x in os.listdir(a) if x.startswith(".g4-restore")]
        if NOTE in now and p.returncode == 0 or NOTE not in now and p.returncode and any(x.startswith("Before Restoring") for x in os.listdir(a)):
            bad.append((how, p.returncode, "the note that it isn't finished", NOTE in now))
        cut += p.returncode != 0
        if lost or half or gone or left or (p.returncode and not re.search("unplugged|isn't connected|can't be read|aren't on|couldn't be copied|disk", err)):
            bad.append((how, p.returncode, "lost", lost[:3], "half", half[:3], "gone", gone[:3], "left", left, err[-300:]))
        if p.returncode == 0 and how == ["Pictures", "--replace"] and any(now.get(k) != v for k, v in good.items() if k.startswith(b"Pictures/")):
            bad.append((how, "said it was restored, and it isn't"))
        plug()
        for x in os.listdir(a):
            if x.startswith(("Before Restoring", "Pictures (")):
                shutil.rmtree(a + "/" + x)
        if NOTE in now:
            os.unlink(os.fsencode(a) + b"/" + NOTE)
        shutil.rmtree(a + "/.local/share/Trash", ignore_errors=True)
    ok(not bad, "%d of %d restores had the disk pulled out from under them: nothing lost, nothing half there, and it's said (seed %d)" % (cut, n, seed), bad[:3])
    ok(cut > 1, "(enough of them)", cut)
    ok(g4("verify", "--all").st == 0, "the backups are as they were")
    # in the middle, and rsync has done what it can and ended before the engine looks at the disk (every three seconds); or not until after
    for slow in (False, True):
        for how, at in ((["Pictures", "--replace"], ".g4-restore-"), ([".", "--merge"], "Before Restoring")):
            plug()
            for x in os.listdir(a):
                if x.startswith(("Before Restoring", "Pictures (", ".g4-restore", os.fsdecode(NOTE))):
                    (shutil.rmtree if os.path.isdir(a + "/" + x) else os.unlink)(a + "/" + x)
            for k in range(0, 40, 2):
                put("%s/Pictures/%d.raw" % (a, k), b"newer %d" % k)
            was = {k: v["sha"] for k, v in look(a).items() if "sha" in v}
            p, kids = held_up(s, *how, at=at)
            if at[0] == ".":
                some_of(kids, "Pictures")
            seen = "/proc/%d/root%s/run/g4-backup/view/%s/home/aroha/Pictures/" % (p.pid, ROOT, s)
            for x in os.listdir(seen):     # (it has read them all once, to check them: the rest would come out of memory, and all be well)
                f = os.open(seen + x, os.O_RDONLY)
                os.posix_fadvise(f, 0, 0, os.POSIX_FADV_DONTNEED)
                os.close(f)
            unplug()
            if not slow:
                signal_all(kids, signal.SIGCONT)
            out, err = p.communicate(timeout=60)
            now, left = {k: v["sha"] for k, v in look(a).items() if "sha" in v}, os.listdir(a)
            ok(p.returncode == 5 and err.startswith("g4-backup: The backup disk isn't connected any more.\n") and not re.search("^restored", out, re.M),
               "pulled out in the middle (%s): that's what is said, not that it's restored" % " ".join(how), (p.returncode, out[-200:], err[:300]))
            ok(not [x for x in left if x.startswith((".g4-restore", "Pictures ("))] and not [k for k, v in was.items() if v not in now.values()], "no half copies stay behind, and nothing's lost", left)
            ok((NOTE in now) == (how[0] == "."), "a home folder that's put back in part has its note", left)
    plug()


def t_restorecut():
    """The Mac's power goes while files are being restored, or just after"""
    if not log_writes_here():
        return
    a, b = fresh_homes(15)
    for i in range(6):
        put("%s/Pictures/%d.raw" % (a, i), rnd.randbytes(1 << 20))
    os.chown(a + "/Pictures", A, A)
    g4("setup", new_disk(120))
    g4("run")
    s = snaps()[-1]
    good = {k: v["sha"] for k, v in look(a).items() if "sha" in v and not k.startswith(SKIP)}
    log = Logged("home", 90)
    os.makedirs(T + "/new", exist_ok=True)
    sh("mount", "-o", "loop", log.img, T + "/new")
    shutil.rmtree(T + "/new/lost+found")
    sh("cp", "-a", a + "/.", T + "/new/")
    newer = {}
    for f in ("Pictures/1.raw", "Pictures/2.raw", "Documents/folder 1/file 1.txt", "Documents/folder 2/file 2.txt", "Documents/folder 3/file 3.txt"):
        put(T + "/new/" + f, rnd.randbytes(70000))
        newer[f] = hashlib.sha256(b"0:" + open(T + "/new/" + f, "rb").read()).digest()
    sh("umount", T + "/new")
    sh("mount", "-o", "noatime", log.start(), a)
    try:
        for how, word in ((("Pictures", "--replace"), "replaced"), (("Documents/folder 1/file 1.txt", "--keep-both"), "kept"), ((".", "--merge"), "merged")):
            r = g4("restore", s, *how, uid=A)
            log.mark(word)
            ok(r.st == 0, "(restored: %s)" % " ".join(how), r.err)
    finally:
        sh("umount", a)
        log.end()
    n = int(os.environ.get("G4B_CUTS", "12"))
    # just after it says it's done, with nothing on the disk but what it had waited for; and at any other moment
    cuts = at_marks(log) + [(k, rnd.random(), None) for k in some_stops(log, n)]
    lost, undone, unsaid = [], [], []
    for k, some, word in cuts:
        log.after(k, T + "/cut.now", some)
        sh("mount", "-o", "loop", T + "/cut.now", T + "/new")
        try:
            now = {x: v["sha"] for x, v in look(T + "/new").items() if "sha" in v}
        finally:
            sh("umount", T + "/new")
        every = set(now.values())
        lost += [(k, f) for f, v in newer.items() if v not in every]
        whole = all(now.get(x) == v for x, v in good.items())
        if any(x.startswith(b"Before Restoring") for x in now) and not whole and NOTE not in now or word and NOTE in now:
            unsaid.append((k, word, whole))
        if word:
            at = {x: v for x, v in good.items() if word == "merged" or (word == "replaced" and x.startswith(b"Pictures/"))}
            undone += [(word, x) for x, v in at.items() if now.get(x) != v]
            if word == "kept" and not [x for x in now if x.startswith(b"Documents/folder 1/file 1 (from") and now[x] == good[b"Documents/folder 1/file 1.txt"]]:
                undone.append((word, "file 1"))
    ok(not lost, "the power cut at %d moments of %d: whatever was here before is still here, in its place, the Trash or put aside" % (len(cuts), len(log.stops)), lost[:4])
    ok(not undone, "and once it says it's restored, it is, whatever happens next", (len(undone), undone[:4]))
    ok(not unsaid, "a home folder that's put back in part has a note in it that says so, and one that's done hasn't", unsaid[:4])
    log.clear()
    os.unlink(T + "/cut.now")
    # what one that was cut short had copied is cleared away by the next
    left = a + "/Pictures/.g4-restore-Ab3dE9"
    put(left + "/1.raw", rnd.randbytes(1 << 20))
    os.chown(left, A, A)
    os.utime(left, (time.time() - 3600,) * 2)
    os.makedirs(a + "/Pictures/.g4-restore-mine and more")
    os.unlink(a + "/Pictures/1.raw")
    r = g4("restore", s, "Pictures/1.raw", uid=A)
    ok(r.st == 0 and not os.path.exists(left) and os.path.exists(a + "/Pictures/.g4-restore-mine and more"), "what one that was cut short had copied so far is cleared away by the next", (r.st, r.err, os.listdir(a + "/Pictures")))


def another_disk(at, mb=16, fs="ext4"):
    """A second disk, that has nothing to do with backups, mounted at AT. (its device, and its file)"""
    img = T + "/another.img"
    with open(img, "wb") as f:
        f.truncate(mb << 20)
    sh("mkfs." + fs, *(("-q", "-F", "-L", "Photos Disk") if fs == "ext4" else ()), img)
    d = sh("losetup", "--show", "-f", img).strip()
    os.makedirs(at, exist_ok=True)
    sh("mount", d, at)
    if fs == "ext4":
        os.chown(at, A, A)
    return d, img


def mounted_at(d):
    return [re.sub(r"\\(\d{3})", lambda x: chr(int(x[1], 8)), l.split()[4]) for l in open("/proc/self/mountinfo") if l.split(" - ")[1].split()[1] == d]


def is_free(d):
    """Nothing has this device in use any more"""
    try:
        os.close(os.open(d, os.O_RDWR | os.O_EXCL))
        return True
    except OSError:
        return False


def t_ejected():
    """Another disk is ejected while g4-backup is at work: it's let go of there and then, with all that was copied to it"""
    a, b = fresh_homes(5)
    put(a + "/Pictures/vid", rnd.randbytes(50 << 20))
    os.chown(a + "/Pictures", A, A)
    g4("setup", new_disk(400))
    g4("run")
    s, stick, photo = snaps()[0], T + "/stick", rnd.randbytes(3 << 20)
    for way in "private", "shared":              # (does the Mac tell its mounts to other views of them?)
        sh("mount", "--make-r" + way, "/")
        for what in "browse", "backup":
            d, img = another_disk(stick, fs="vfat" if what == "browse" else "ext4")
            with open(stick + "/photo.jpg", "wb") as f:
                f.write(photo)
            if what == "browse":
                q, _ = look_in(A)
            else:
                put(a + "/Pictures/vid", rnd.randbytes(50 << 20))
                p, kids, _ = caught("Pictures/vid", 1 << 20)
            r = subprocess.run(["umount", stick], stderr=subprocess.PIPE, text=True)
            free = is_free(d)
            with open(img, "rb") as f:
                whole = f.read().find(photo[:4096]) >= 0
            ok(not r.returncode and free and whole, "ejected during a %s (mounts are %s): it's let go of, and the photo's on it" % (what, way), (r.stderr, free, whole))
            if what == "browse":
                q.stdin.close()
                q.wait()
            else:
                signal_all(kids, signal.SIGCONT)
                ok(p.wait() == 0, "and the backup goes on to its end", p.returncode)
            sh("losetup", "-d", d)
        # the disk that files are being put back on is another matter
        d, img = another_disk(stick, 100)
        p = subprocess.Popen([ENGINE, "restore", s, "Pictures", "--to", stick + "/Back"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                             env={"PATH": os.environ["PATH"], "PKEXEC_UID": str(A), "ASAN_OPTIONS": "detect_leaks=0"})
        end = time.time() + 60
        while time.time() < end and p.poll() is None and not (os.path.isdir(stick + "/Back") and os.listdir(stick + "/Back")):
            time.sleep(.003)
        kids = children(p.pid)
        signal_all(kids, signal.SIGSTOP)
        r = subprocess.run(["umount", stick], stderr=subprocess.PIPE, text=True)
        ok(r.returncode and mounted_at(d) == [stick], "the disk that files are being put back on is in use, and says so (mounts are %s)" % way, (r.returncode, r.stderr, mounted_at(d)))
        signal_all(kids, signal.SIGCONT)
        out, err = p.communicate()
        ok(p.returncode == 0 and open(stick + "/Back/Pictures/vid", "rb").read(4096), "they're all put back", (p.returncode, err))
        r = subprocess.run(["umount", stick], stderr=subprocess.PIPE, text=True)
        ok(not r.returncode and is_free(d), "and then it can be ejected", r.stderr)
        sh("losetup", "-d", d)
    sh("mount", "--make-rprivate", "/")


def t_mountinside():
    """Another disk is mounted in a folder that's put back over the one that's there: in the Trash, it would be emptied with it"""
    a, b = fresh_homes(20)
    at = a + "/Documents/Archive"
    os.makedirs(at)
    os.chown(at, A, A)
    g4("setup", new_disk(120))
    g4("run")
    s = snaps()[-1]
    d, _ = another_disk(at)
    put(at + "/only copy.jpg", b"the only one there is", A)
    put(a + "/Documents/folder 1/file 1.txt", b"newer version", A)
    r = g4("restore", s, "Documents", "--replace", uid=A)
    ok(mounted_at(d) == [at] and open(at + "/only copy.jpg").read() == "the only one there is", "it's where it was", mounted_at(d))
    ok(r.st == 1 and "Another disk is mounted" in r.err and open(a + "/Documents/folder 1/file 1.txt", "rb").read() == b"newer version", "it says why, and changes nothing", (r.st, r.err))
    ok(not [n for n in os.listdir(a) if n.startswith(".g4-restore")], "nothing half done is left", os.listdir(a))
    r = g4("restore", s, "Documents/folder 1", "--replace", uid=A)
    ok(r.st == 0 and open(a + "/Documents/folder 1/file 1.txt", "rb").read() != b"newer version", "a folder beside it is put back as ever", (r.st, r.err))
    r = g4("restore", s, "Documents", "--keep-both", uid=A)
    ok(r.st == 0 and mounted_at(d) == [at], "and so is a second copy of the whole", (r.st, r.err, mounted_at(d)))
    # mounted there only while the files are copied: seen as well
    sh("umount", at)
    p, kids = held_up(s, "Documents", "--replace")
    sh("mount", d, at)
    signal_all(kids, signal.SIGCONT)
    out, err = p.communicate(timeout=60)
    ok(p.returncode and mounted_at(d) == [at], "mounted while the files are copied: it stays where it is too", (p.returncode, err, mounted_at(d)))
    ok(os.path.exists(a + "/Documents/folder 2") and not [n for n in os.listdir(a) if n.startswith(".g4-restore")], "and so does the rest", os.listdir(a))
    sh("umount", at)
    sh("losetup", "-d", d)
    r = g4("restore", s, "Documents", "--replace", uid=A)
    ok(r.st == 0, "once it's ejected, the folder is put back", (r.st, r.err))


def t_bindinside():
    """A folder of the same disk, mounted a second time in a home folder (a line in fstab with "bind")"""
    a, b = fresh_homes(8)
    put(HOMES + "/store/song.ogg", b"la la la", A)
    os.makedirs(a + "/Music")
    os.chown(a + "/Music", A, A)
    os.chown(HOMES + "/store", A, A)
    g4("setup", new_disk(120))
    sh("mount", "--bind", HOMES + "/store", a + "/Music")
    r = g4("run")
    with mounted():
        there = os.path.exists("%s/%s/home/aroha/Music/song.ogg" % (mac(), snaps()[-1]))
    ok(r.st == 0 and (there or "aroha/Music. What's in it isn't in this backup" in g4("problems").out), "what's in it is in the backup, or it's said that it isn't", (there, g4("problems").out))
    r = g4("restore", snaps()[-1], "Documents/folder 1/file 1.txt", "--to", a + "/Music", uid=A)
    ok(r.st == 0 and os.path.exists(HOMES + "/store/file 1.txt"), "what's put back in it is in it, not below", (r.st, r.err, os.listdir(HOMES + "/store")))
    sh("umount", a + "/Music")


def t_intodisk():
    """The pictures were moved to a second disk, which is mounted where they were. One of them is wanted back"""
    a, b = fresh_homes(8)
    put(a + "/Pictures/holiday.jpg", b"beach", A)
    os.chown(a + "/Pictures", A, A)
    g4("setup", new_disk(120))
    g4("run")
    s, at = snaps()[-1], a + "/Pictures"
    os.unlink(at + "/holiday.jpg")
    d, _ = another_disk(at)
    r = g4("restore", s, "Pictures/holiday.jpg", uid=A)
    ok(r.st == 0 and os.path.exists(at + "/holiday.jpg"), "it's put back where it's said to be: on that disk", (r.st, r.out, r.err, os.listdir(at)))
    r = g4("restore", s, "Pictures/holiday.jpg", "--to", at + "/New", uid=A)
    ok(r.st == 0 and os.path.exists(at + "/New/holiday.jpg"), "and in a new folder on it", (r.st, r.out, r.err))
    os.unlink(at + "/holiday.jpg")
    r = g4("restore", s, ".", "--merge", uid=A)
    ok(r.st == 0 and os.path.exists(at + "/holiday.jpg"), "and when everything's put back", (r.st, r.out, r.err))
    sh("umount", at)
    ok(is_free(d) and not os.listdir(at), "nothing's in the folder below", os.listdir(at))
    sh("losetup", "-d", d)


def t_standing():
    """Files are being restored from the oldest backup, and whoever's doing that has left it standing"""
    a, b = fresh_homes(5)
    g4("setup", new_disk(260, opts=("-m", "0")))
    for i in range(30):
        put("%s/Old/%d.raw" % (a, i), rnd.randbytes(2 << 20))
    g4("run")
    first = snaps()[0]
    os.chown(a + "/Old", A, A)
    was = {k: v["sha"] for k, v in look(a + "/Old").items() if "sha" in v}
    shutil.rmtree(a + "/Old")
    for i in range(3):
        put(a + "/Pictures/vid", rnd.randbytes(50 << 20))
        g4("run")
    had = snaps()
    ok(had[0] == first and len(had) == 4, "(a disk that's nearly full)", had)
    p, kids = held_up(first, "Old")
    os.kill(p.pid, signal.SIGSTOP)
    put(a + "/Pictures/vid", rnd.randbytes(150 << 20))
    r = g4("run")
    ok(r.st == 8 and snaps() == had and "so it can't be deleted yet" in r.err, "one that only fits if the oldest goes: none of the others is deleted for it", (r.st, r.err, snaps()))
    put(a + "/Pictures/vid", rnd.randbytes(50 << 20))
    r = g4("run")
    ok(r.st == 0 and first in snaps() and had[1] not in snaps(), "it isn't waited for for ever: the next oldest makes way", (r.st, r.err, snaps()))
    signal_all([p.pid] + kids, signal.SIGCONT)
    out, err = p.communicate(timeout=60)
    got = {k: v["sha"] for k, v in look(a + "/Old").items() if "sha" in v} if os.path.isdir(a + "/Old") else {}
    ok(p.returncode == 0 and got == was, "and all that was being restored comes back", (p.returncode, len(got), len(was), err[-400:]))


def t_lastcopy():
    """Every backup has a small problem that never goes away. Then the disk with ben's home folder on it dies."""
    a, b = fresh_homes(20)
    g4("setup", new_disk(300, opts=("-m", "0")))
    os.makedirs(a + "/Stick")
    sh("mount", "-t", "tmpfs", "-o", "size=1m", "tmpfs", a + "/Stick")

    def day():
        for k in range(5):
            put("%s/Pictures/%d.raw" % (a, k), rnd.randbytes(11 << 20))
        r = g4("run")
        if r.st:
            ok(False, "a day's backup", r.err)

    def bens():
        with mounted():
            at = ["%s/%s/home/ben/Documents" % (mac(), x) for x in snaps()]
            return [x for x in at if os.path.isdir(x) and sum(len(f) for _, _, f in os.walk(x)) >= 20]
    for i in range(3):
        day()
    ok(state()["problems"] == "1" and len(bens()) == 3, "(each backup has one lasting problem)", (state()["problems"], bens()))
    os.rename(b, T + "/ben's disk")
    for i in range(8):
        day()
    ok(bens() and len(snaps()) < 11, "eight more on a full disk: one with ben's files is still kept", (bens(), snaps()))
    os.rename(T + "/ben's disk", b)
    sh("umount", a + "/Stick")


SHORT = r"""/* g4-backup's own list of "folder 3" in a new backup breaks off after two names, as on a bad place of the disk */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#define READDIR(type, name) \
type *name(DIR *d) \
{ \
	static type *(*real)(DIR *); \
	static int seen; \
	char l[64], p[4096]; \
	int was = errno; \
	if (!real) real = (type *(*)(DIR *))dlsym(RTLD_NEXT, #name); \
	snprintf(l, sizeof l, "/proc/self/fd/%d", dirfd(d)); \
	ssize_t n = readlink(l, p, sizeof p - 1); \
	if (n > 0 && !strncmp(program_invocation_short_name, "g4-backup", 9)) { \
		p[n] = 0; \
		if (strstr(p, "/.try-") && strstr(p, "/home/aroha/Documents/folder 3") && ++seen > 4) { \
			errno = EIO; \
			return NULL; \
		} \
	} \
	errno = was;            /* (no /proc in the root that rsync gets: not the list's fault) */ \
	return real(d); \
}
READDIR(struct dirent, readdir)
READDIR(struct dirent64, readdir64)
"""


def t_shortlist():
    """The disk can't give the list of a new backup's folder to its end: that backup doesn't pass for whole"""
    a, b = fresh_homes(60)
    g4("setup", new_disk(120))
    with open(T + "/short.c", "w") as f:
        f.write(SHORT)
    sh("cc", "-shared", "-fPIC", "-O1", "-o", T + "/short.so", T + "/short.c", "-ldl")
    p = subprocess.run([ENGINE, "run"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                       env={"PATH": os.environ["PATH"], "LD_PRELOAD": T + "/short.so", "ASAN_OPTIONS": "detect_leaks=0:verify_asan_link_order=0"})
    with mounted():
        listed = [sum("home/aroha/Documents/folder 3/" in l for l in open("%s/%s/manifest" % (mac(), x), errors="surrogateescape")) for x in snaps()]
    there = len(os.listdir(a + "/Documents/folder 3"))
    ok(listed and listed[-1] < there, "(a list that breaks off: %s of %d)" % (listed, there), p.stderr[-300:])
    ok("folder 3 couldn't be read back" in g4("problems").out and state()["problems"] == "1", "it's one of the problems that the backup had", (state()["problems"], g4("problems").out))
    ok(g4("run").st == 0 and state()["problems"] == "0", "and the next one, without it, has none", g4("problems").out)


def t_caller():
    """Started by a program that ignores how its children end, holds signals back and has set limits, as any account's can"""
    a, b = fresh_homes(20)
    for h, u in ((a, A), (b, B)):
        put(h + "/Attic/0.raw", rnd.randbytes(300000), u)
    g4("setup", new_disk(300))

    def odd():
        signal.signal(signal.SIGCHLD, signal.SIG_IGN)
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        signal.pthread_sigmask(signal.SIG_BLOCK, (signal.SIGTERM, signal.SIGCHLD))
        resource.setrlimit(resource.RLIMIT_FSIZE, (200000, 200000))
        signal.setitimer(signal.ITIMER_REAL, .5)
    how = dict(preexec_fn=odd, restore_signals=False, env={"PATH": os.environ["PATH"], "ASAN_OPTIONS": "detect_leaks=0:abort_on_error=0", "PKEXEC_UID": str(A)})
    p = subprocess.run([ENGINE, "run"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, **how)
    ok(p.returncode == 0 and state()["result"] == "ok", "none of that counts for a backup", (p.returncode, p.stderr))
    for h, n in ((a, "aroha"), (b, "ben")):
        same_as_backup(h, n, snaps()[-1], "it's whole: " + n)
    was = snaps()
    put(a + "/Pictures/vid", rnd.randbytes(50 << 20))
    p, kids, _ = caught("Pictures/vid", 1 << 20, **how)
    writer(kids, "/.vid.")
    out, err = p.communicate(timeout=60)
    ok(p.returncode == 1 and snaps() == was and state()["result"] == "failed", "and one whose rsync broke off isn't called finished", (p.returncode, snaps(), state(), err))
    p, kids, _ = caught("Pictures/vid", 1 << 20, **how)
    r = g4("stop")
    signal_all(kids, signal.SIGCONT)
    p.communicate(timeout=60)
    ok(p.returncode == 3 and snaps() == was and state()["result"] == "stopped", "it can be stopped as ever", (p.returncode, r.err, state()["result"]))
    ok(g4("run").st == 0, "the next one goes on from there")
    same_as_backup(a, "aroha", snaps()[-1], "and is whole")


def t_held():
    """Control-Z in the terminal it was started from, and Stop for one that stands still"""
    import pty
    fresh_homes(60, 60)
    g4("setup", new_disk(400))
    shell, screen = pty.fork()
    if not shell:                  # (as a shell does it: a job of its own, in front)
        signal.signal(signal.SIGTTOU, signal.SIG_IGN)
        job = os.fork()
        if not job:
            os.setpgid(0, 0)
            os.tcsetpgrp(0, os.getpid())
            os.execve(ENGINE, [ENGINE, "run"], {"PATH": os.environ["PATH"], "ASAN_OPTIONS": "detect_leaks=0", "PKEXEC_UID": str(A)})
        os._exit(os.waitstatus_to_exitcode(os.waitpid(job, 0)[1]) & 255)
    end = time.time() + 20
    while not os.path.exists(ROOT + "/run/g4-backup/status") and time.time() < end:
        time.sleep(.01)
    p = int(open(ROOT + "/run/g4-backup/lock").read())

    def now():
        try:
            return open("/proc/%d/stat" % p).read().rsplit(")", 1)[1].split()[0]
        except OSError:
            return "gone"
    os.write(screen, b"\x1a")
    time.sleep(1)
    ok(now() != "T", "Control-Z doesn't leave it standing with the lock, for everybody", now())
    if now() != "gone":
        os.kill(p, signal.SIGSTOP)
    r, end = g4("stop"), time.time() + 20
    while now() not in ("gone", "Z") and time.time() < end:
        time.sleep(.1)
    ok(now() in ("gone", "Z"), "Stop ends one that stands still", (now(), r.st, r.err))
    if now() not in ("gone", "Z"):
        os.kill(p, signal.SIGCONT)
    os.waitpid(shell, 0)
    ok(g4("run").st == 0, "and the next one goes on from there")


def t_alone():
    """The window that files are being restored from is closed or ends, or they're told to stop"""
    a, b = fresh_homes(4, big=100)
    g4("setup", new_disk(300))
    g4("run")
    s, note = snaps()[-1], os.fsencode(a) + b"/" + NOTE
    good = {k: v["sha"] for k, v in look(a).items() if "sha" in v and not k.startswith(SKIP)}
    newer = {b"Pictures/%d.raw" % i: rnd.randbytes(3000 + i) for i in range(0, 100, 2)}

    def change():
        for x in os.listdir(a):
            if x.startswith("Before Restoring"):
                shutil.rmtree(a + "/" + x)
        for f, data in newer.items():
            put(a + "/" + f.decode(), data, A)
        return now()

    def now():
        return {k: v["sha"] for k, v in look(a).items() if "sha" in v and k != NOTE}

    def undone():
        n = now()
        return [k for k, v in good.items() if n.get(k) != v]

    def told_to_stop(p, kids):
        while not (w := re.match(r"begun (\d+)$", l := p.stdout.readline())):
            if not l:
                raise SystemExit("it never said that it had begun")
        k = as_uid(A, "kill", "-TERM", w.group(1))       # (what the window does)
        signal_all(kids, signal.SIGCONT)
        out, err = p.communicate(timeout=60)
        return k, out, err

    change()
    p, kids = held_up(s, ".", "--merge", at="Before Restoring")
    ok(undone() and os.path.exists(note) and b"Before Restoring" in open(note, "rb").read() and os.stat(note).st_uid == A, "while a home folder's being put back, a note in it says that it isn't finished")
    p.stdout.close()
    p.stderr.close()
    signal_all(kids, signal.SIGCONT)
    p.wait(timeout=120)
    ok(p.returncode == 0 and not undone() and not os.path.exists(note), "the window ends in the middle: all of it's put back even so, and the note goes", (p.returncode, undone()[:3]))
    was = change()
    p, kids = held_up(s, ".", "--merge", at="Before Restoring")
    k, out, err = told_to_stop(p, kids)
    n = now()
    ok(p.returncode == 3 and re.search("^aside ", out, re.M) and not re.search("^restored", out, re.M), "told to stop: it does, and says where what it replaced is", (p.returncode, k, out[-300:], err[-300:]))
    ok(undone() and os.path.exists(note), "and the note stays")
    ok(not [f for f, v in was.items() if v not in n.values()] and not [f for f, v in n.items() if v not in was.values() and v not in good.values()], "nothing's lost, and nothing's half there")
    r = g4("restore", s, ".", "--merge", uid=A)
    ok(r.st == 0 and not undone() and not os.path.exists(note), "once more finishes it", (r.st, r.err, undone()[:3]))
    was = change()
    p = subprocess.Popen([ENGINE, "restore", s, ".", "--merge"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                         env={"PATH": os.environ["PATH"], "PKEXEC_UID": str(A), "ASAN_OPTIONS": "detect_leaks=0"})
    p.stdout.close()
    p.wait(timeout=120)
    ok(p.returncode == 3 and now() == was and not os.path.exists(note), "nobody's waiting for it any more before it begins: nothing's changed", p.returncode)
    p, kids = held_up(s, "Pictures", "--replace")
    some_of(kids, "Pictures")
    k, out, err = told_to_stop(p, kids)
    ok(p.returncode == 3 and now() == was and not [x for x in os.listdir(a) if x.startswith(".g4-restore")], "one folder, told to stop: nothing's changed, and what was copied so far is gone",
       (p.returncode, k, out[-300:], err[-300:], os.listdir(a)))
    p, kids = held_up(s, "Pictures", "--replace")
    p.stdout.close()
    p.stderr.close()
    signal_all(kids, signal.SIGCONT)
    p.wait(timeout=120)
    ok(p.returncode == 0 and not undone(), "and if the window ends, it's put back", (p.returncode, undone()[:3]))


def t_popt():
    """rsync takes more options from ~/.popt, a program to start among them: none that has more rights than its owner"""
    a, b = fresh_homes(4)
    g4("setup", new_disk(120))
    g4("run")
    put(a + "/.popt", b"rsync alias --whole-file --whole-file --rsh=%s/x\n" % a.encode())
    put(a + "/x", b"#!/bin/sh\ncat '%s/etc/shadow' > '%s/stolen' 2>&1\nexit 1\n" % (ROOT.encode(), a.encode()), mode=0o755)
    r = g4("restore", snaps()[0], "Documents", "--to", a + "/Back", "--user", "aroha")
    ok(not os.path.exists(a + "/stolen"), "an administrator restores for somebody: no program of theirs is given the right to read everything")
    ok(r.st == 0 and not differ(look(a + "/Documents"), look(a + "/Back/Documents")), "and all of it comes back", (r.st, r.err))


def t_joined():
    """Somebody's files brought into another account: the backups stay theirs alone"""
    fresh_homes(3)
    u, new = new_disk(120), HOMES + "/mere"
    g4("setup", u)
    g4("run")
    os.makedirs(new)
    os.chown(new, 1005, 1005)
    with open(ROOT + "/etc/passwd", "a") as f:
        f.write("mere:x:1005:1005::%s:/bin/bash\n" % new)
    for d in ("/home", "/etc/skel"):
        os.makedirs(ROOT + d, exist_ok=True)
    r = g4("import", "backup", u, conf()["folder"], "latest", "aroha", "mere")
    ok(r.st == 0 and os.path.isdir(new + "/Documents"), "an administrator brings aroha's files into a new account", (r.st, r.err))
    r = g4("restore", snaps()[0], "Documents", "--to", new + "/Back", uid=1005)
    ok(r.st == 1 and not os.path.exists(new + "/Back"), "it can't look in aroha's backups, now or later", (r.st, r.out, r.err))


# Names at the top of a home folder that a list of files could take for something else: a remark, an option, a rule, the end of a line
LISTED = (b"#todo.txt", b";old", b"#Attic/in it.txt", b"; and so on/deeper/x", b" before", b"after ", b"-rf", b"--delete", b"- no", b"+ yes", b"!", b"*", b"[a]", b"?",
          b"new\nline", b"#new\n#line", b"a\rb", b"\r", b"\\#043x", b"~", b"host:x", b"%n", b"'\"", b"\x01\xff")


def t_listed():
    """What has to be copied again is named in a list, and in that list a # or ; can be the start of a remark"""
    a, b = fresh_homes(4)
    top = os.fsencode(a) + b"/"
    for i, n in enumerate(LISTED):
        put(top + n, rnd.randbytes(5000 + i))
    g4("setup", new_disk(300))
    g4("run")
    s = snaps()[-1]
    with mounted(False):
        for n in LISTED:
            flip(os.fsencode("%s/%s/home/aroha/" % (mac(), s)) + n, 99)
    r = g4("verify")
    ok(r.st == 7 and len(re.findall("^damaged ", r.out, re.M)) == len(LISTED), "a bit has turned in %d files with odd names: each is found" % len(LISTED), r.out)
    r = g4("run")
    ok(r.st == 0 and state()["problems"] == "0", "the next backup copies them again", (r.st, r.err, g4("problems").out))
    same_as_backup(a, "aroha", snaps()[-1], "and has every one of them")
    log = a + "/#Attic/log"
    put(log, b"00000001" * 8192 * 640)          # (40 MB)
    p = racer("rewrite", log, "640", "once", uid=A)
    r = g4("run")
    wrote = p.communicate()[0]
    with mounted():
        whole, seen = one_piece("%s/%s/home/aroha/#Attic/log" % (mac(), snaps()[-1]))
    ok("wrote 2" in wrote and r.st == 0 and whole and seen == {b"00000002"}, "one that's written to as it's copied is copied again too", (wrote, r.st, seen))
    # brought into a new account: the copies are read back, and one that isn't right is taken away and copied again
    u = new_disk(300)
    os.makedirs(MNT, exist_ok=True)
    sh("mount", DEV, MNT)
    want = old_home(MNT + "/hana")
    for i, n in enumerate(LISTED):
        want[os.fsdecode(n)] = d = rnd.randbytes(5000 + i)
        put(os.fsencode(MNT + "/hana/") + n, d, 0)
    want["Pictures/film.mov"] = d = rnd.randbytes(60 << 20)
    put(MNT + "/hana/Pictures/film.mov", d, 0)
    os.chmod(MNT + "/hana", 0o777)
    sh("umount", MNT)
    put(ROOT + "/etc/g4linux/setup-pending", b"", 0)

    def spoiled(names):
        """An import, and each of these copies spoiled after it's written and before it's read back"""
        home = os.fsencode(account("hemi", 1007)) + b"/"
        p = subprocess.Popen(["strace", "-f", "-qq", "-o", "/dev/null", "-e", "inject=syncfs:delay_enter=3000000:when=1", ENGINE, "import", "copy", u, "hana", "hemi"],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={"PATH": os.environ["PATH"], "ASAN_OPTIONS": "detect_leaks=0"})
        end = time.time() + 60
        while time.time() < end and not all(os.path.exists(home + os.fsencode(n)) for n in want):
            time.sleep(.01)
        time.sleep(.3)
        for n in names:
            flip(home + n, 99)
        return p
    p = spoiled(LISTED)
    out, err = p.communicate(timeout=120)
    ok(p.returncode == 0 and b"lost 0\n" in out, "brought into a new account, and all of those spoiled on the way", (p.returncode, out[-300:], err))
    check_copy(HOMES + "/hemi", want, 1007, "they're copied again, every one")
    # and if that second copy breaks off
    p = spoiled([b"Pictures/film.mov"])
    for l in p.stdout:
        if l == b"checking\n":
            break
    hit = under_way(p, HOMES + "/hemi/Pictures", "film.mov")
    signal_all(hit, signal.SIGKILL)
    out, err = p.communicate(timeout=120)
    ok(hit and p.returncode not in (0, 3), "the second copy breaks off: it isn't said that everything's here", (hit, p.returncode, out[-300:], err))
    ok(stat.S_IMODE(os.stat(HOMES + "/hemi").st_mode) == 0o750, "and the home folder isn't left with the other disk's permissions", oct(os.stat(HOMES + "/hemi").st_mode))
    r = g4("import", "copy", u, "hana", "hemi")
    ok(r.st == 0, "once more finishes it", (r.st, r.out[-300:], r.err))
    check_copy(HOMES + "/hemi", want, 1007, "and it's all there")


def t_lastwith():
    """Every backup has one small problem, a disk mounted in ben's home folder. Then the disk with all of ben's home folder on it dies, and there's still one."""
    for way in ("gone", "empty", "not mounted", "gone, and a file of it damaged in every backup"):
        a, b = fresh_homes(20)
        g4("setup", new_disk(300, opts=("-m", "0")))
        os.makedirs(b + "/Stick")
        sh("mount", "-t", "tmpfs", "-o", "size=1m", "tmpfs", b + "/Stick")

        def day():
            for k in range(5):
                put("%s/Pictures/%d.raw" % (a, k), rnd.randbytes(11 << 20))
            r = g4("run")
            if r.st:
                ok(False, "a day's backup", r.err)

        def bens():
            with mounted():
                at = ["%s/%s/home/ben/Documents" % (mac(), x) for x in snaps()]
                return [x for x in at if os.path.isdir(x) and sum(len(f) for _, _, f in os.walk(x)) >= 20]
        for i in range(3):
            day()
        was = state()["problems"], len(bens())
        sh("umount", b + "/Stick")
        shutil.rmtree(b)
        if way in ("empty", "not mounted"):
            os.makedirs(b)
            os.chown(b, B, B)
        if way == "not mounted":
            with open(ROOT + "/etc/fstab", "w") as f:
                f.write("UUID=0000 %s ext4 noatime 0 2\n" % b)
        if "damaged" in way:
            with mounted(False):
                flip("%s/%s/home/ben/Documents/folder 1/file 1.txt" % (mac(), snaps()[-1]), 5)
            ok(g4("verify", "--all").st == 7 and state()["damaged-backups"] == "3", "(damaged in all three)", state())
        for i in range(8):
            day()
        ok(was == ("1", 3) and state()["problems"] == "1", "(one problem in each, before and after)", (was, state()["problems"]))
        ok(bens() and len(snaps()) < 11, "ben's home folder is %s: eight more on a full disk, and one with ben's files is still kept" % way, (bens(), snaps()))


def under_way(p, folder, name, but=""):
    """Waits until an import's rsync is at this file, by its half copy's name (.NAME.a1B2c3; not BUT), and stops it there. (its processes)"""
    end = time.time() + 60
    while time.time() < end and p.poll() is None:
        kids = [x for x in children(p.pid) if comm(x) == "rsync"]
        signal_all(kids, signal.SIGSTOP)
        if kids and os.path.isdir(folder) and any(re.match(r"\.%s\.\w{6}$" % re.escape(name), x) and x != but for x in os.listdir(folder)):
            return kids
        signal_all(kids, signal.SIGCONT)
        time.sleep(.001)
    return []


def comm(pid):
    try:
        with open("/proc/%d/comm" % pid) as f:
            return f.read().strip()
    except OSError:
        return ""


def bad_place(rel):
    """From here on the disk can't read this file (until it's plugged in again)"""
    with mounted() as m:
        at, n = map(int, re.search(r"^ *0: +0\.\. *\d+: +(\d+)\.\. *\d+: +(\d+):", sh("filefrag", "-v", "-b512", m + "/" + rel), re.M).groups())
    all_ = os.path.getsize(IMG) // 512
    with open(T + "/table", "w") as f:
        f.write("0 %d linear %s 0\n%d %d error\n%d %d linear %s %d\n" % (at, loop, at, n, at + n, all_ - at - n, loop, at + n))
    sh("dmsetup", "suspend", DM)
    sh("dmsetup", "load", DM, T + "/table")
    sh("dmsetup", "resume", DM)


def t_cutcopy():
    """A home folder copied by hand, brought in two goes: what the first had brought is read back as well"""
    fresh_homes(2)
    u = new_disk(400)
    os.makedirs(MNT, exist_ok=True)
    sh("mount", DEV, MNT)
    want = old_home(MNT + "/hana")
    for i in range(60):
        want["Pictures/%d.raw" % i] = d = rnd.randbytes(1 << 20)
        put(MNT + "/hana/Pictures/%d.raw" % i, d, 0)
    os.link(MNT + "/hana/Pictures/0.raw", MNT + "/hana/Pictures/0 again.raw")
    want["Pictures/0 again.raw"] = want["Pictures/0.raw"]
    sh("umount", MNT)
    put(ROOT + "/etc/g4linux/setup-pending", b"", 0)

    def cut():
        for _ in range(12):
            h = account("hemi", 1007)
            p = subprocess.Popen([ENGINE, "import", "copy", u, "hana", "hemi"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={"ASAN_OPTIONS": "detect_leaks=0"})
            end = time.time() + 60
            while p.poll() is None and time.time() < end and not (os.path.isdir(h + "/Pictures") and len([x for x in os.listdir(h + "/Pictures") if x[0] != "."]) > 4):
                time.sleep(.002)
            p.send_signal(signal.SIGTERM)
            p.communicate()
            with open(ROOT + "/run/g4-backup/lock") as f:     # (its rsync takes a moment more)
                fcntl.flock(f, fcntl.LOCK_EX)
            came = sorted(x for x in os.listdir(h + "/Pictures") if x[0] != "." and "again" not in x and x != "a.jpg")
            if p.returncode and 3 < len(came) < 60:
                return h, came
        raise Exception("never cut short with something there")
    h, came = cut()
    flip(h + "/Pictures/" + came[1], 4000)
    r = g4("import", "copy", u, "hana", "hemi")
    ok(r.st == 0 and "lost 0\n" in r.out, "cut short with %d of 60 there, and one of those isn't right: it goes on" % len(came), (r.st, r.out[-300:], r.err))
    check_copy(h, want, 1007, "and that one is copied again")
    ok(os.stat(h + "/Pictures/0.raw").st_ino == os.stat(h + "/Pictures/0 again.raw").st_ino, "a file with two names is still one")
    # the disk pulled out as what had come is being read back
    h, came = cut()
    p = subprocess.Popen([ENGINE, "import", "copy", u, "hana", "hemi"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={"ASAN_OPTIONS": "detect_leaks=0"})
    for l in p.stdout:
        if l == b"checking\n":
            break
    kids = children(p.pid)
    signal_all(kids, signal.SIGSTOP)
    unplug()
    signal_all(kids, signal.SIGCONT)
    out, err = p.communicate(timeout=60)
    ok(p.returncode == 5 and b"disconnected" in err and b"couldn't be checked" not in err and not [x for x in came if not os.path.exists(h + "/Pictures/" + x)],
       "the disk pulled out as those are read back: that's what is said, and they stay", (p.returncode, out[-300:], err[:300]))
    plug()
    ok(g4("import", "copy", u, "hana", "hemi").st == 0, "connected again, it's finished")
    check_copy(h, want, 1007, "and all of it is there")
    # one that has come, and that the disk can't read any more
    h, came = cut()
    bad_place("hana/Pictures/" + came[1])
    r = g4("import", "copy", u, "hana", "hemi")
    list_ = h + "/Not Brought From the Backup.txt"
    ok(r.st == 7 and "lost 1\n" in r.out and os.path.exists(list_) and "Pictures/" + came[1] in open(list_).read(), "one that had come, and can't be read from the disk any more: it's said that it couldn't be checked",
       (r.st, r.out[-300:], r.err, os.path.exists(list_) and open(list_).read()))
    check_copy(h, want, 1007, "and it stays")
    plug()


def t_cutpower():
    """The power goes while files are brought: rsync has no time to clear up what it was at. The next go does, and takes nothing else for that"""
    fresh_homes(2)
    u = new_disk(400)
    os.makedirs(MNT, exist_ok=True)
    sh("mount", DEV, MNT)
    want = old_home(MNT + "/hana")
    # (names of people's own that look like a half copy's, beside the file they'd be of)
    for n, size in (("Pictures/film.mov", 80 << 20), (".bashrc", 900), (".bashrc.backup", 800), ("Pictures/.film.mov.poster", 700), ("Pictures/.old.a1B2c3", 600)):
        want[n] = d = rnd.randbytes(size)
        put(MNT + "/hana/" + n, d, 0)
    sh("umount", MNT)
    put(ROOT + "/etc/g4linux/setup-pending", b"", 0)
    skel = [".bashrc.sample", ".xinitrc.sample"]
    account("hemi", 1007)
    for n in skel:
        put(ROOT + "/etc/skel/" + n, b"an example\n", 0)

    def halves(h):
        return sorted(os.path.relpath(d + "/" + n, h) for d, _, f in os.walk(h) for n in f if re.search(r"^\..+\.\w{6}$", n) and os.path.relpath(d + "/" + n, h) not in want)
    try:
        for what in ("film.mov", "bashrc"):
            h = account("hemi", 1007)
            p = subprocess.Popen([ENGINE, "import", "copy", u, "hana", "hemi"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={"ASAN_OPTIONS": "detect_leaks=0"})
            kids = under_way(p, h + "/Pictures", "film.mov", ".film.mov.poster")
            if what == "bashrc":                    # (over too soon to be caught: made as rsync names it)
                put(h + "/.bashrc.Zq81xY", want[".bashrc"][:512], 1007)
            signal_all([p.pid] + children(p.pid), signal.SIGSTOP)
            signal_all(children(p.pid) + [p.pid], signal.SIGKILL)
            p.communicate(timeout=60)
            with open(ROOT + "/run/g4-backup/lock") as f:
                fcntl.flock(f, fcntl.LOCK_EX)
            left = [x for x in halves(h) if x not in skel]
            ok(kids and any(what in x for x in left), "(cut off with a half copy of %s there)" % what, left)
            r = g4("import", "copy", u, "hana", "hemi")
            ok(r.st == 0 and "lost 0\n" in r.out, "it goes on", (r.st, r.out[-300:], r.err))
            ok(halves(h) == skel, "the half copy has gone, and what a new account is given hasn't", halves(h))
            check_copy(h, want, 1007, "nor have files whose names only look like that")
    finally:
        for n in skel:
            os.unlink(ROOT + "/etc/skel/" + n)


def t_linkedaway():
    """A folder that has moved to another disk since, with a link in its place: put back, it's on the Mac's own again, and needs its room there"""
    a, b = fresh_homes(5)
    away = T + "/away"
    shutil.rmtree(away, ignore_errors=True)
    g4("setup", new_disk(200))
    for i in range(10):
        put("%s/Big/%d.raw" % (a, i), rnd.randbytes(4 << 20))
    os.chown(a + "/Big", A, A)
    g4("run")
    s = snaps()[-1]
    shutil.move(a + "/Big", away)
    os.symlink(away, a + "/Big")
    os.lchown(a + "/Big", A, A)
    undo = small_home(30)
    try:
        was = look(a)
        r = g4("restore", s, ".", "--merge", uid=A)
        ok(r.st == 8 and "room" in r.err and not differ(was, look(a)), "there's no room for it: said before anything's touched", (r.st, r.err, differ(was, look(a))[:3], os.listdir(a)))
    finally:
        undo()
    r = g4("restore", s, ".", "--merge", uid=A)
    kept = [x for x in os.listdir(a) if x.startswith("Before Restoring")]
    ok(r.st == 0 and not os.path.islink(a + "/Big") and len(os.listdir(a + "/Big")) == 10 and len(os.listdir(away)) == 10 and kept and os.path.islink("%s/%s/Big" % (a, kept[0])),
       "with room, it's back: a folder, with the link among what was replaced, and the other disk's own as they were", (r.st, r.err, kept))
    shutil.rmtree(away)


def t_onlythose():
    """A file that's written to as it's copied is copied again, and nothing else comes with it: not what's left out, nor the system's swap file"""
    a, b = fresh_homes(4)
    out, swap = a + "/Left out.iso", ROOT + "/swapfile"
    put(out, rnd.randbytes(3 << 20))
    put(a + "/.config/g4linux/backup-leave-out", b"Left out.iso\n")
    put(swap, rnd.randbytes(3 << 20), 0, 0o600)
    g4("setup", new_disk(400), "--system", "yes")
    try:
        for whose, path, uid, to in (("aroha's", a + "/Documents/database", A, "home/aroha/Documents/database"), ("the system's", ROOT + "/etc/database", 0, "system/etc/database")):
            put(path, b"00000001" * 8192 * 640, uid)
            p = racer("rewrite", path, "640", "once", uid=uid)
            r = g4("run")
            wrote = p.communicate()[0]
            with mounted():
                d = "%s/%s/" % (mac(), snaps()[-1])
                whole, home, system = one_piece(d + to)[0], os.listdir(d + "home/aroha"), os.listdir(d + "system")
            ok("wrote 2" in wrote and r.st == 0 and whole, "one of %s, written to as it was copied, is copied again" % whose, (wrote, r.st, r.err))
            ok("Left out.iso" not in home and set(system) <= {"etc", "usr", "var"}, "and nothing comes with it: not what's left out, nor the swap file", (home, system))
            os.unlink(path)
        same_as_backup(b, "ben", snaps()[-1], "(the rest is exact)")
    finally:
        os.unlink(swap)


def t_welcome():
    """The mark that says the desktop has greeted somebody stays behind, or it wouldn't greet them in the new account. All that's beside it comes along"""
    a, b = fresh_homes(4)
    mine = {".config/g4linux/dock.conf": b"[Dock]\nsize=48\n", ".config/g4linux/appearance": b"dark\n", ".config/g4linux/wallpaper": b"/usr/share/x.jpg\n",
            ".config/g4linux/words": b"kia\nora\n", ".config/g4linux/mail/welcomed": b"a file of that name in another folder\n",
            ".config/g4linux/welcomed too": b"one whose name begins so\n", "welcomed": b"one of their own\n"}
    for n, data in mine.items():
        put(a + "/" + n, data)
    put(a + "/.config/g4linux/welcomed", b"")
    sh("chown", "-R", "%d:%d" % (A, A), a + "/.config")
    u = new_disk(400)
    g4("setup", u)
    g4("run")
    with mounted(ro=False) as m:
        folder = os.path.basename(mac())
        os.makedirs(m + "/Old Mac")
        sh("cp", "-a", a, m + "/Old Mac/aroha")
    for what, how in (("a backup", ("backup", u, folder, "latest", "aroha")), ("a plain copy", ("copy", u, "Old Mac/aroha"))):
        home = account("hemi", 1007)
        r = g4("import", *how, "hemi")
        ok(r.st == 0 and "lost 0" in r.out, "a home folder brought out of %s" % what, (r.st, r.out[-300:], r.err))
        ok(not os.path.lexists(home + "/.config/g4linux/welcomed"), "the mark that they've been welcomed isn't")
        bad = [n for n, data in mine.items() if not os.path.isfile(home + "/" + n) or open(home + "/" + n, "rb").read() != data or os.stat(home + "/" + n).st_uid != 1007]
        ok(not bad, "and everything beside it is", bad)


TESTS = [n[2:] for n in list(globals()) if n.startswith("t_")]
if __name__ == "__main__" and sys.argv[1:2] == ["--race"]:
    race(*sys.argv[2:])
elif __name__ == "__main__":
    want = sys.argv[1:] or TESTS
    print("seed", seed)
    try:
        for t in want:
            print("==", t, flush=True)
            try:
                globals()["t_" + t]()
            except (Exception, SystemExit):
                traceback.print_exc()
                ok(False, t + " broke off")
                signal_all(children(os.getpid()), signal.SIGKILL)      # (what it had going keeps the disk in use)
                time.sleep(1)
                for m in (T + "/media", MNT):
                    if os.path.ismount(m):
                        sh("umount", m, check=False)
    finally:
        end_disk()
    print("== %d passed, %d failed" % (passed, failed))
    sys.exit(bool(failed))
