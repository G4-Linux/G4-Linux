#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""An update as one image on a small Mac of its own (a disk of 48 MB, ext4, with the VM's own programs): what may go wrong, in minutes.

  scripts/tests/update-image-small.py [PART...] [--tool FILE] [--finish N] [--mixed N] [--seed N]     (in the forge VM; FILE: another installer/g4-update-image)
  scripts/tests/update-image-small.py --keep update-image-journal-N.json     what "kept" goes by, written anew by the program as it is now

On it kernel r17 runs, r24 came with the last update and wasn't started yet, and an image brings r25: so r24 goes. The parts:
  doubts   somebody changes a file as the image is unpacked; one that was cut off comes back from a backup, or is written another way; "waits" while
           Portage or g4-update is at work; starts that never come to its end; a folder that's mounted; a list with odd names; the order of a library
           and its link; an old program that runs as root and has another name; GRUB's menu can't be made, or starts another kernel than its first
  list     forge/update-image.py, on two systems of three files each: what it says of folders, of what the discs leave out, and of whose the files are; and
           which steps of a package's own it knows
  kept     a small Mac as the program of an earlier update left it, cut off at some places (update-image-journal-*.json, one for each number that JOURNAL
           has had): the program as it is now finishes it, and it ends as with the one that wrote it. With a number that isn't known it does nothing, and
           says so. And what the program writes now is still like one of these: if not, the number has to go up
  g4       what g4 and g4-update make of the answers, and a big file over a line that breaks
  power    the power goes at every place it can. Everything that's written to that disk is recorded, write for write (dm-log-writes), while the image is
           put in place and somebody else fills whatever room is given back, and makes and removes files beside the kernels. Then the disk
           is made again as it was after each of those writes, and asked, as at a start:
             - GRUB, by its own reading of the disk (grub-fstest, which like GRUB doesn't look into ext4's journal): is there a menu, and is the
               kernel it starts by itself there, to the last byte?
             - at MIXED (400) places also with the last writes in another order, as a disk may take them between two flushes;
             - at FINISH (60) places Linux: "g4-update-image finish" as the next start does it. Then it's the old system or the new one, and GRUB starts it.
"""
import argparse
import binascii
import glob
import hashlib
import json
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import types

K, RUNS, MB = "sys-kernel/g4linux-kernel", "7.3.9-g4linux-r17", 1 << 20
NAME = "image-2027-u25-from-u24-up"
HERE = os.path.abspath(__file__)
INSTALLER = os.path.realpath(os.path.join(os.path.dirname(HERE), "../../installer"))


def kernel(r):
    """A kernel of 1.5 MB, always the same for its name."""
    return random.Random(r).randbytes(3 * MB // 2)


def md5(b):
    return hashlib.md5(b).hexdigest()


# ---- In the small Mac ----
def write(p, b, mode=0o644):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f:
        f.write(b if isinstance(b, bytes) else b.encode())
    os.chmod(p, mode)


def entry(cpv, slot, files, built, counter):
    text = "".join(f"dir {d}\n" for d in sorted({os.path.dirname(p) for p in files})) + "".join(f"obj {p} {md5(b)} 1000\n" for p, b in files.items())
    text += LINK.format(3) if cpv == "a/b-1" else ""
    for k, v in dict(SLOT=slot, BUILD_TIME=str(built), COUNTER=str(counter), CONTENTS=text).items():
        write(f"/var/db/pkg/{cpv}/{k}", v)
    for p, b in files.items():
        write(p, b)
        os.utime(p, (1000, 1000))


OLD = {"/etc/b.conf": b"old\n", "/opt/b-root": b"an old program\n", "/opt/libb.so.1.3": b"3"}
NEW = {"/etc/b.conf": b"new\n", "/opt/b-root": b"a new program\n", "/opt/libb.so.1.4": b"4", "/srv/doc/b-2/README": b"about b\n"}
FOLDERS = [["/boot", 0o755, 0, 0], ["/etc", 0o755, 0, 0], ["/opt", 0o755, 0, 0], ["/srv", 0o755, 0, 0], ["/srv/doc", 0o755, 0, 0], ["/srv/doc/b-2", 0o2750, 0, 35]]
LINK = "sym /opt/libb.so.1 -> libb.so.1.{} 1000\n"


def files_of(r):
    return {f"/boot/vmlinux-7.3.9-g4linux-{r}": kernel(r), f"/boot/config-7.3.9-g4linux-{r}": f"config {r}\n".encode()}


def furnish():
    for d in ("var/lib/g4linux", "var/cache/edb", "etc/g4linux", "boot/grub", "tmp", "stubs", "opt", "var/log"):
        os.makedirs("/" + d, exist_ok=True)
    for n, (r, b) in enumerate((("r17", 17), ("r24", 24))):
        entry(f"{K}-7.3.9-{r}", f"7.3.9-{r}", files_of(r), b, n + 1)
    entry("a/b-1", "0", OLD, 5, 3)
    os.symlink("libb.so.1.3", "/opt/libb.so.1")
    os.chmod("/opt/b-root", 0o4755), os.utime("/opt/b-root", (1000, 1000))
    write("/var/lib/portage/world", f"a/b\n{K}\n{K}:7.3.9-r17\n")
    write("/etc/passwd", "root:x:0:0:root:/root:/bin/bash\nme:x:1000:1000::/home/me:/bin/bash\n"), write("/etc/group", "root:x:0:\ngames:x:35:me\nme:x:1000:\n")
    os.symlink("opt", "/programs")
    write("/etc/os-release", 'NAME="G4 Linux"\nVERSION_ID="2027"\n'), write("/etc/g4linux/revision", "24\n"), write("/etc/init.d/g4-update-boot", "g4-update-image finish\n"), write("/etc/runlevels/boot/g4-update-boot", "")
    write("/stubs/depmod", "#!/bin/sh\n", 0o755)
    # (As the real one ends: beside, then written over what's there.)
    write("/stubs/grub-mkconfig", """#!/bin/bash
[ "$1" = -o ] && exec 3>&1 > "$2.new"
echo 'set default="0"'
for k in $(ls /boot/vmlinux-* | sort -rV); do echo "menuentry 'G4 Linux, ${k##*/}' --class gnu-linux \\$menuentry_id_option 'gnulinux-${k##*/vmlinux-}' {
	linux	$k root=/dev/sda3 ro quiet
}"; done
printf '# %.0s' {1..3000}; echo; echo "### END /etc/grub.d/45_g4linux_update ###"
umask 077; cat "$2.new" > "$2"; rm "$2.new"
""", 0o755)
    subprocess.run(["/stubs/grub-mkconfig", "-o", "/boot/grub/grub.cfg"], check=True)
    # The image.
    new = files_of("r25") | NEW
    data, entries = b"".join(new.values()), []
    for cpv, slot, built in ((f"{K}-7.3.9-r25", "7.3.9-r25", "25"), ("a/b-2", "0", "6")):
        mine = [p for p in new if p.startswith("/boot") == ("kernel" in cpv)]
        text = "".join(f"dir {d}\n" for d in sorted({os.path.dirname(p) for p in mine})) + "".join(f"obj {p} {md5(new[p])} 1000\n" for p in mine) + (LINK.format(4) if cpv == "a/b-2" else "")
        fs = []
        for n, v in (("BUILD_TIME", built), ("CONTENTS", text), ("COUNTER", ""), ("SLOT", slot)):
            fs.append(dict(name=n, size=len(v), mode=0o644, uid=0, gid=0, time=10**12))
            data += v.encode()
        entries.append(dict(package=cpv, built=built, files=fs, mode=0o755, uid=0, gid=0))
    packed = subprocess.run(["zstd", "-qc"], input=data, stdout=subprocess.PIPE, check=True).stdout
    old_paths = hashlib.sha256("\n".join(sorted(["dir /etc", "dir /opt", "sym /opt/libb.so.1", *(f"obj {p}" for p in OLD)])).encode()).hexdigest()
    one = lambda p, n: dict(kind="f", path=p, md5=md5(new[p]), uid=0, gid=0, time=10**12, mode=0o4755 if "root" in p else 0o644, size=len(new[p]), n=n, had=p in OLD, there=p in OLD,
                            old=md5(OLD[p]) if p in OLD else None, was=[md5(OLD[p])] if p in OLD else [])
    d = dict(format=1, release="2027", revision=25, flavour="up", data=dict(name=NAME, size=len(packed), sha256=hashlib.sha256(packed).hexdigest()),
             packages=[dict(old=None, old_built=None, old_paths=None, new=f"{K}-7.3.9-r25"), dict(old="a/b-1", old_built="5", old_paths=old_paths, new="a/b-2")],
             gone=[], again=False, kernel=dict(package=f"{K}-7.3.9-r25", slot="7.3.9-r25", name="7.3.9-g4linux-r25"), names=["a/b:0"], choices={},
             libraries_go=[], needed=[], users={"root": 0}, groups={"root": 0, "games": 35}, links={"/programs": "/opt"}, dirs=FOLDERS, going=[dict(path="/opt/libb.so.1.3", kind="f", was=[md5(b"3")], time=1000)], folders=[], entries=entries, hooks=["depmod", "grub"],
             files=[dict(path="/opt/libb.so.1", kind="l", to="libb.so.1.4", uid=0, gid=0, time=10**12, was=["libb.so.1.3"], had=True, there=True)] + [one(p, n) for n, p in enumerate(new)])
    d["from"] = 24
    write(f"/tmp/{NAME}.data", packed)
    write(f"/tmp/{NAME}.list", subprocess.run(["zstd", "-qc"], input=json.dumps(d).encode(), stdout=subprocess.PIPE, check=True).stdout)
    write("/tmp/index", f"PACKAGES: 2\n\nCPV: {K}-7.3.9-r25\nBUILD_TIME: 25\n\nCPV: a/b-2\nBUILD_TIME: 6\n")


def richer():
    """More in the image, so that there's a step of every kind to it: a package built again as the same version, with a file that only gets a new time, one
    with two names, one that has another name on this Mac, settings that G4 Linux set itself; and a package that goes, with its folder."""
    unpack = lambda f: subprocess.run(["zstd", "-dqc", f"/tmp/{NAME}.{f}"], stdout=subprocess.PIPE, check=True).stdout
    d, data = json.loads(unpack("list")), unpack("data")
    at = "/opt/c/"
    old = {at + "tool": b"tool 1\n", at + "data": b"data\n", at + "twin-1": b"twins 1\n", at + "twin-2": b"twins 1\n", at + "stays": b"stays\n", "/etc/c.conf": b"as the package has it\n"}
    new = old | {at + "tool": b"tool 2\n", at + "twin-1": b"twins 2\n", at + "twin-2": b"twins 2\n", "/etc/c.conf": b"as the new one has it\n"}
    entry("c/d-1", "0", old, 7, 4), entry("e/f-1", "0", {"/opt/e/f": b"f\n"}, 8, 5)
    write("/etc/c.conf", "as G4 Linux has it\n"), os.link(at + "stays", "/opt/mine")
    write("/var/lib/portage/world", open("/var/lib/portage/world").read() + "c/d\n")
    paths = lambda c: hashlib.sha256("\n".join(sorted(" ".join(l.split(" ")[:2]) for l in open(f"/var/db/pkg/{c}/CONTENTS").read().splitlines())).encode()).hexdigest()
    split, more = sum(f["size"] for f in d["files"] if "n" in f), b""
    n = sum("n" in f for f in d["files"])
    for p in new:
        f = dict(kind="f", path=p, md5=md5(new[p]), uid=0, gid=0, time=2 * 10**12, mode=0o644, size=len(new[p]), had=True, there=True, old=md5(old[p]), was=[md5(old[p])])
        if p == "/etc/c.conf":
            f["was"].append(md5(b"as G4 Linux has it\n"))
        if p == at + "stays":
            f["keep"] = True
        elif p == at + "twin-2":
            f["same"] = at + "twin-1"
        else:
            f["n"], n, more = n, n + 1, more + new[p]
            if p == at + "twin-1":
                f["linked"] = True
        d["files"].append(f)
    text, files = open("/var/db/pkg/c/d-1/CONTENTS").read(), []
    for p in new:
        text = text.replace(f"obj {p} {md5(old[p])} 1000", f"obj {p} {md5(new[p])} 2000")
    data = data[:split] + more + data[split:]
    for k, v in (("BUILD_TIME", "9"), ("CONTENTS", text), ("COUNTER", ""), ("SLOT", "0")):
        files.append(dict(name=k, size=len(v), mode=0o644, uid=0, gid=0, time=2 * 10**12))
        data += v.encode()
    d["entries"].append(dict(package="c/d-1", built="9", files=files, mode=0o755, uid=0, gid=0))
    d["packages"].append(dict(old="c/d-1", old_built="7", old_paths=paths("c/d-1"), new="c/d-1"))
    d["gone"].append(dict(old="e/f-1", old_built="8", old_paths=paths("e/f-1")))
    d["going"].append(dict(path="/opt/e/f", kind="f", was=[md5(b"f\n")], time=1000)), d["folders"].append("/opt/e")
    d["dirs"].append(["/opt/c", 0o755, 0, 0]), d["names"].extend(["c/d:0", "e/f:0"])
    d["hooks"] = [*json.loads(os.environ["LISTS"]), "depmod", "grub"]
    packed = subprocess.run(["zstd", "-qc"], input=data, stdout=subprocess.PIPE, check=True).stdout
    d["data"].update(size=len(packed), sha256=hashlib.sha256(packed).hexdigest())
    write(f"/tmp/{NAME}.data", packed)
    write(f"/tmp/{NAME}.list", subprocess.run(["zstd", "-qc"], input=json.dumps(d).encode(), stdout=subprocess.PIPE, check=True).stdout)


def inside(what, tool):
    """In the chroot. The tool itself, with what this Mac hasn't got (Portage, g4-setup) answered for."""
    import importlib.machinery
    import importlib.util
    os.environ["PATH"] = "/stubs:/usr/bin:/usr/sbin"
    os.umask(0o022)
    if what in ("furnish", "richer"):
        return globals()[what]()
    loader = importlib.machinery.SourceFileLoader("image", tool)
    sys.dont_write_bytecode = True
    I = importlib.util.module_from_spec(importlib.util.spec_from_loader("image", loader))
    loader.exec_module(I)
    I.SPARE, I.ROOM, I.like_portage = MB, 0, lambda: None
    real, uname = subprocess.run, os.uname()
    I.after = lambda: None

    def run(a, *r, **k):
        if "g4-update-needs" in " ".join(a):
            return subprocess.CompletedProcess(a, 0, f"{K}-7.3.9-r25\na/b-2\n" + "c/d-1\n" * os.path.exists("/opt/c"), "")
        if a[0] == "portageq":
            return subprocess.CompletedProcess(a, 0, "/etc\n", "")
        return real(a, *r, **k)
    I.subprocess = types.SimpleNamespace(**{n: getattr(subprocess, n) for n in dir(subprocess)} | {"run": run})
    os.uname = lambda: types.SimpleNamespace(release=os.environ["RUNS"], machine=uname.machine)
    exec(os.environ.get("ALSO", ""), {"I": I, "os": os, "sys": sys, "time": time, "write": write, "subprocess": subprocess})
    args = ["apply", f"/tmp/{NAME}.list", f"/tmp/{NAME}.data", "/tmp/index"] if what == "apply" else [what]
    try:
        return I.main(args)
    except I.Not as e:
        print(e)
        return 3
    except I.Cannot as e:
        print(e)
        return 4
    except OSError as e:
        print(f"{type(e).__name__}: {e}")
        return 4 if not os.path.exists(I.HOME + "/journal") else 6 if I.no_room(e) else 5


# ---- Outside ----
def sh(*a, **k):
    return subprocess.run(a, check=True, stdout=subprocess.PIPE, text=True, **k).stdout.strip()


class Mounted:
    """A disk as this small Mac's /, with the VM's own programs in it."""
    BINDS = ("usr", "proc", "dev", "tool")

    def __init__(self, device, at, *options):
        self.at = at
        os.makedirs(at, exist_ok=True)
        sh("mount", *options, device, at)
        for d in self.BINDS:
            os.makedirs(f"{at}/{d}", exist_ok=True)
        for n in ("bin", "lib", "sbin", "lib64"):
            if os.path.islink("/" + n) and not os.path.lexists(f"{at}/{n}"):
                os.symlink(os.readlink("/" + n), f"{at}/{n}")
        for a, b in (("/usr", "usr"), ("/proc", "proc"), ("/dev", "dev"), (f"{os.path.dirname(at)}/tool", "tool")):
            sh("mount", "--bind", a, f"{at}/{b}")

    def run(self, what, runs=RUNS, also="", start=subprocess.run, lists="[]"):
        """ALSO: a line of Python for the tool, I, before it begins. LISTS: for "richer", those that are made at the end."""
        return start(["chroot", self.at, "/usr/bin/python3", "-B", "/tool/test", "inside", what, "/tool/g4-update-image"], stdout=subprocess.PIPE,
                     stderr=subprocess.STDOUT, text=True, env={"PATH": "/usr/bin:/usr/sbin", "RUNS": runs, "LC_ALL": "C.UTF-8", "ALSO": also, "LISTS": lists})

    def close(self):
        for d in (*self.BINDS[::-1], ""):
            for n in range(50):                             # (whoever looks at every new mount in the VM may be at it still)
                if not subprocess.run(["umount", f"{self.at}/{d}".rstrip("/")], stderr=subprocess.PIPE if n < 49 else None).returncode:
                    break
                time.sleep(0.2)
            else:
                sys.exit(f"{self.at}/{d} is still in use")


def log_of(f):
    """What dm-log-writes wrote down: [(sector, flags, bytes)]"""
    out = []
    with open(f, "rb") as f:
        magic, version, count, size = struct.unpack("<QQQI", f.read(28))
        assert magic == 0x6A736677736872 and version == 1, "no log"
        f.seek(size)
        for _ in range(count):
            head = f.read(size)
            sector, n, flags, _ = struct.unpack("<QQQQ", head[:32])
            if flags & 12:                                  # (a discard, a mark: nothing follows)
                assert not flags & 4, "discards aren't expected here"
                continue
            out.append((sector * size, flags, f.read(n * size)))
    return out


def reads(disk, path):
    r = subprocess.run(["grub-fstest", disk, "cat", path], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return r.stdout if not r.returncode and not r.stderr else None


def grub(disk, known={}):
    """What GRUB would start by itself, or what's wrong."""
    menu = reads(disk, "/boot/grub/grub.cfg")
    if not menu:
        return "no menu", True
    first = re.search(rb"^\s*linux\s+(/boot/vmlinux-(\S+))", menu, re.M)
    if not first or b"### END" not in menu:
        return "half a menu", True
    name = first[2].decode()
    has = reads(disk, first[1].decode())
    want = known.setdefault(name, binascii.crc32(kernel(name.rsplit("-", 1)[1])))
    if has is None:
        return f"{name}, which isn't there", True
    return (name, False) if binascii.crc32(has) == want else (f"{name}, which isn't whole", True)


def main():
    if missing := [p for p in ("grub-fstest", "mkfs.ext4", "dmsetup", "zstd", "curl") if not shutil.which(p, path="/usr/bin:/usr/sbin")]:
        print("couldn't run: not here:", *missing)
        return 2
    if os.getuid():
        os.execvp("sudo", ["sudo", sys.executable, "-B", HERE, *sys.argv[1:]])
    if "OWN_VIEW" not in os.environ:                        # (its mounts are nobody else's)
        os.execvpe("unshare", ["unshare", "--mount", "--propagation", "private", sys.executable, "-B", HERE, *sys.argv[1:]], os.environ | {"OWN_VIEW": "1"})
    a = argparse.ArgumentParser()
    a.add_argument("parts", nargs="*", default=["doubts", "list", "kept", "g4", "power"])
    a.add_argument("--keep", metavar="FILE")
    a.add_argument("--tool", default=INSTALLER + "/g4-update-image")
    a.add_argument("--finish", type=int, default=60), a.add_argument("--mixed", type=int, default=400), a.add_argument("--seed", type=int, default=random.randrange(10**6))
    a = a.parse_args()
    tool = os.path.realpath(a.tool)
    if a.keep:
        a.keep, a.parts = os.path.abspath(a.keep), ["kept"]
    print(f"(--seed {a.seed}, {tool})", flush=True)
    W = tempfile.mkdtemp(prefix="update-image-small.", dir="/dev/shm")
    os.chmod(W, 0o755)
    try:
        return try_out(W, a, tool)
    finally:
        # (If something here broke, it may still be mounted.)
        for l in open("/proc/self/mounts").read().splitlines()[::-1]:
            if l.split()[1].startswith(W + "/"):
                subprocess.run(["umount", "-l", l.split()[1]])
        shutil.rmtree(W)


def try_out(W, a, tool):
    os.makedirs(W + "/tool")
    shutil.copyfile(HERE, W + "/tool/test"), shutil.copyfile(tool, W + "/tool/g4-update-image")
    disk = f"{W}/disk"
    with open(disk, "wb") as f:
        f.truncate(48 * MB)
    sh("mkfs.ext4", "-q", "-m", "0", "-b", "4096", "-J", "size=4", disk)
    m = Mounted(disk, f"{W}/mac", "-o", "loop")
    r = m.run("furnish")
    m.close()
    assert not r.returncode, r.stdout
    assert grub(disk)[0] == "7.3.9-g4linux-r24"
    left = ""
    for p in a.parts:
        print(f"---- {p}", flush=True)
        if p == "power" and subprocess.run("modprobe dm-log-writes; dmsetup targets | grep -q ^log-writes", shell=True, stderr=subprocess.PIPE).returncode:
            left = "left out: the power, as nothing here can record what's written to a disk (dm-log-writes)"
            print(left)
            continue
        PARTS[p](W, a)
    print(f"{passed} passed, {failed} failed{', ' * bool(left)}{left}")
    return 1 if failed else 77 if left else 0


def said(right, what, *more):
    global passed, failed
    passed, failed = passed + bool(right), failed + (not right)
    print("PASS" if right else "FAIL", what, *(() if right else more), flush=True)


passed = failed = 0


# ---- What may be another way than it was thought ----
def doubts(W, _):
    def mac():
        m = Mounted(shutil.copyfile(f"{W}/disk", f"{W}/now"), f"{W}/mac", "-o", "loop")
        m.has = lambda p: open(m.at + p).read() if os.path.exists(m.at + p) else None
        m.kernels = lambda: " ".join(sorted(f.rsplit("-", 1)[1] for f in os.listdir(m.at + "/boot") if f.startswith("vmlinux")))
        m.old = lambda: (m.has("/etc/b.conf"), m.has("/etc/g4linux/revision"), m.kernels(), os.path.exists(m.at + HOME)) == ("old\n", "24\n", "r17 r24", False)
        m.new = lambda kernels="r17 r25", update="25": (m.has("/etc/b.conf"), m.has("/etc/g4linux/revision"), m.kernels(), os.path.exists(m.at + HOME)) == ("new\n", update + "\n", kernels, False)
        return m
    HOME = "/var/lib/g4linux/image"
    # Stopped as step N begins, as if the power went. (What was begun in this start is of another one after it: BOOT.)
    cut = lambda n: f"t = I.take; c = [0]\ndef take(s):\n    c[0] += 1\n    c[0] < {n} or os._exit(9)\n    t(s)\nI.take = take"
    boot = "I.this_start = lambda: 'another'"

    m = mac()
    r = m.run("apply")
    said(not r.returncode and m.new() and not r.stdout, "nothing goes wrong: the new system", r.returncode, r.stdout, m.kernels())
    said(os.readlink(m.at + "/opt/libb.so.1") == "libb.so.1.4" and sorted(os.listdir(m.at + "/opt")) == ["b-root", "libb.so.1", "libb.so.1.4"], "... a library, its link", os.listdir(m.at + "/opt"))
    m.close()

    unpacked = "s = I.stage\ndef stage(*a):\n    s(*a); {}\nI.stage = stage"
    for what, do, stays in (("changes settings", 'open("/etc/b.conf", "a").write("mine\\n")', ("/etc/b.conf", "old\nmine\n")),
                            ("gives a program other rights", 'os.chmod("/opt/b-root", 0o755)', None),
                            ("puts a file where a new one comes", 'write("/opt/libb.so.1.4", "mine")', ("/opt/libb.so.1.4", "mine")),
                            ("changes an old kernel's file", 'write("/boot/config-7.3.9-g4linux-r24", "mine")', ("/boot/config-7.3.9-g4linux-r24", "mine"))):
        m = mac()
        r = m.run("apply", also=unpacked.format(do))
        is_old = m.has("/etc/g4linux/revision") == "24\n" and m.kernels() == "r17 r24" and not os.path.exists(m.at + HOME) and os.path.exists(m.at + "/var/db/pkg/a/b-1")
        said(r.returncode == 3 and is_old and (not stays or m.has(stays[0]) == stays[1]), f"somebody {what} as it's unpacked: Portage's, and theirs stays ({r.stdout.strip()})", r.returncode)
        m.close()

    why = lambda m: m.has("/var/log/g4-update.log").strip().split("finished: ", 1)[-1].rstrip(")")

    # Note: what's still to be done, changed and written as the tool writes it.
    def note(m, change):
        f = f"{m.at}{HOME}/journal"
        j = json.loads(open(f).readline())
        change(j)
        t = json.dumps(j)
        write(f, f"{t}\n{hashlib.sha256(t.encode()).hexdigest()}\n")

    def later(m):
        write(f"{m.at}/etc/g4linux/revision", "27\n"), write(f"{m.at}/etc/b.conf", "from update 27\n")

    def backup(m):
        sh("cp", "-a", f"{m.at}{HOME}", f"{m.at}/saved"), shutil.rmtree(f"{m.at}{HOME}"), os.rename(f"{m.at}/saved", f"{m.at}{HOME}")
    for what, do, conf in (("came back from a backup", backup, "old\n"), ("... on a Mac that has update 27 by now", lambda m: (backup(m), later(m)), "from update 27\n"),
                           ("lay there as update 27 came", later, "from update 27\n"), ("is written another way", lambda m: note(m, lambda j: j.update(format=2)), "old\n"),
                           ("doesn't say from which update", lambda m: note(m, lambda j: j.pop("from")), "old\n"),
                           ("lay there as release 2028 came, with an update 24 of its own", lambda m: write(m.at + "/etc/os-release", "VERSION_ID=2028\n"), "old\n"),
                           ("had a package in it that was removed since", lambda m: shutil.rmtree(m.at + "/var/db/pkg/a/b-1"), "old\n")):
        m = mac()
        assert m.run("apply", also=cut(1)).returncode == 9
        do(m)
        was = (m.has("/etc/g4linux/revision"), m.kernels(), m.has("/boot/grub/grub.cfg"))
        r = m.run("finish", also=boot)
        said(not r.returncode and "can't be finished this way" in r.stdout and m.has("/etc/b.conf") == conf and was == (m.has("/etc/g4linux/revision"), m.kernels(), m.has("/boot/grub/grub.cfg"))
             and not os.path.exists(m.at + HOME) and not os.path.exists(m.at + "/var/db/pkg/a/b-2") and "a/b-2" in m.has(HOME + "-packages"), f"one that was cut off {what}: nothing is done, it's Portage's ({why(m)})", r.returncode, r.stdout, m.has("/etc/b.conf"))
        m.close()

    # Waits.
    lock = "import fcntl; os.makedirs('/var/db', exist_ok=True); f = os.open(I.LOCK, os.O_CREAT | os.O_RDWR); fcntl.lockf(f, fcntl.LOCK_EX); r = I.waits\n"
    other = lock.replace("; r = I.waits", "; p = subprocess.Popen(['sleep', '60'])")
    m = mac()
    said(m.run("waits").returncode == 1, "waits: there's none")
    p = m.run("apply", also="t = I.take\ndef take(s):\n    write('/tmp/at', ''); time.sleep(6); I.take = t; t(s)\nI.take = take", start=subprocess.Popen)
    while not os.path.exists(m.at + "/tmp/at") and p.poll() is None:
        time.sleep(0.05)
    r = m.run("waits")
    said(r.returncode == 3 and "is being installed" in r.stdout, f"... it's being put in place at this moment: {r.stdout.strip()}", r.returncode)
    p.communicate()
    said(not p.returncode and m.new(), "... which goes on", p.returncode)
    m.close()
    m = mac()
    m.run("apply", also=cut(3))
    said(m.run("waits").returncode == 0, "waits: cut off in this start")
    holder = subprocess.Popen(["chroot", m.at, "/usr/bin/python3", "-c", "import fcntl, os, time; f = os.open('/var/db/.pkg.portage_lockfile', os.O_CREAT | os.O_RDWR); fcntl.lockf(f, fcntl.LOCK_EX); print(1, flush=True); time.sleep(99)"], stdout=subprocess.PIPE)
    holder.stdout.readline()
    said(m.run("waits").returncode == 0, "... and an emerge has Portage's lock: the same")
    r = m.run("waits", also=boot)
    said(r.returncode == 3, f"cut off in an earlier start, and an emerge has it: {r.stdout.strip()}", r.returncode)
    holder.kill(), holder.wait(), holder.stdout.close()
    r = m.run("waits", also=boot)
    said(r.returncode == 1 and m.new(), f"... and hasn't it any more: {r.stdout.strip()}", r.returncode)
    m.close()

    # Room, and starts that come to nothing.
    m = mac()
    m.run("apply", also=cut(3))
    full = boot + "\nimport errno\ndef take(s): raise OSError(errno.ENOSPC, 'No space left on device')\nI.take = take"
    codes = [m.run("waits", also=full).returncode for _ in range(8)]
    said(codes == [6] * 8 and m.has(HOME + "/tries") == "0", "no room, asked eight times: it says so each time, and waits", codes, m.has(HOME + "/tries"))
    codes = [m.run("finish", also=boot + "\n" + cut(1)).returncode for _ in range(5)]
    r = m.run("finish", also=boot + "\n" + cut(1))
    said(codes == [9] * 5 and not r.returncode and not os.path.exists(m.at + HOME), f"five starts that stop the Mac: the sixth leaves it to Portage ({why(m)})", codes, r.stdout)
    m.close()
    stops = "I.after = lambda: os._exit(9)"
    for n in (8, 9):
        m = mac()
        codes = [m.run("apply", also=stops).returncode, *(m.run("finish", also=f"{boot}\n{stops}").returncode for _ in range(n))]
        r = m.run("finish", also=boot)
        said(codes == [9] * (n + 1) and not r.returncode and m.new(update="25" if n < 9 else "24") and os.path.exists(m.at + HOME + "-packages") == (n == 9),
             f"switched off {n} times as the lists are made: the next start {'makes them' if n < 9 else f'leaves it to Portage ({why(m)})'}", codes, r.stdout)
        m.close()
    m = mac()
    m.run("apply", also=cut(4))
    r = m.run("finish", also=boot + "\np = I.progress\ndef progress(x):\n    p(x); print('SHOWN', open(I.PROGRESS).read().strip())\nI.progress = progress")
    shown = re.findall("^SHOWN ([0-9.]+) Finishing the update$", r.stdout, re.M)
    said(m.new() and len(shown) > 8 and shown == sorted(shown) and not os.path.exists(m.at + "/run/g4linux/update-progress"), f"as a start finishes it g4-splash is told how far it is: {shown[0]} to {shown[-1]}, and nothing is left of that", r.stdout)
    m.close()

    # A folder that's mounted, of the same disk; a list with odd names.
    for what in ("/opt", "/boot/grub/../../opt/b-root", "/var"):
        m = mac()
        there = os.path.normpath(m.at + what)
        sh("mount", "--bind", there, there)
        r = m.run("apply")
        sh("umount", there)
        said(r.returncode == 3 and m.old(), f"something is mounted there, of this very disk: {r.stdout.strip()}", r.returncode)
        m.close()
    for where, odd in (("files", "/etc/../b"), ("files", "etc/b"), ("files", "//etc/b"), ("going", "/etc/"), ("folders", "/"), ("entries", "../b"), ("entries", "a/..")):
        m = mac()
        change = f"d['{where}'][0] = '{odd}'" if where == "folders" else f"d['{where}'][0]['{'package' if where == 'entries' else 'path'}'] = '{odd}'"
        r = m.run("apply", also=f"import json; l = json.load\ndef load(f):\n    d = l(f)\n    d['folders'] = d['folders'] or ['/x']\n    {change}\n    return d\njson.load = load")
        said(r.returncode == 3 and "odd name" in r.stdout and m.old(), f"a list with an odd name in it: {r.stdout.strip()}", r.returncode)
        m.close()

    # The order.
    m = mac()
    m.run("apply", also=cut(1))
    names = [s[2] for s in json.loads(m.has(HOME + "/journal").splitlines()[0])["steps"] if s[0] == "ren"]
    said(names.index("/opt/libb.so.1.4") < names.index("/opt/libb.so.1") < names.index("/opt/b-root"), "a library comes before its link, and both before the programs", names)
    m.close()
    m = mac()
    os.link(m.at + "/opt/b-root", m.at + "/opt/kept")
    m.run("apply")
    modes = [oct(os.stat(m.at + p).st_mode & 0o7777) for p in ("/opt/kept", "/opt/b-root")]
    said(modes == ["0o0", "0o4755"] and m.has("/opt/kept") == "an old program\n", "another name of an old program that ran as root: it doesn't any more", modes)
    m.close()

    # Folders. (The small Mac has no /srv/doc, where the image has a manual: as one from a disc that leaves manuals out.)
    change = lambda line: f"import json; l = json.load\ndef load(f):\n    d = l(f)\n    if 'entries' in d:\n        {line}\n    return d\njson.load = load\n"
    m = mac()
    os.chmod(m.at + "/etc", 0o711)
    r = m.run("apply")
    modes = [(oct(s.st_mode & 0o7777), s.st_uid, s.st_gid) for p in ("/etc", "/srv", "/srv/doc", "/srv/doc/b-2") for s in [os.stat(m.at + p)]]
    said(m.new() and modes == [("0o711", 0, 0), ("0o755", 0, 0), ("0o755", 0, 0), ("0o2750", 0, 35)] and m.has("/srv/doc/b-2/README") == "about b\n", "folders that aren't here are made as they should be, and one that is stays as it is", r.stdout, modes)
    m.close()
    m = mac()
    m.run("apply", also=cut(8))
    was = os.path.isdir(m.at + "/srv/doc/b-2"), m.has("/srv/doc/b-2/README")
    shutil.rmtree(m.at + "/srv")
    r = m.run("finish", also=boot)
    said(was == (True, None) and m.new() and m.has("/srv/doc/b-2/README") == "about b\n", f"somebody takes one away while it waits: {r.stdout.strip()}", was)
    m.close()
    for what, do, also in (("an image that doesn't say a file's folder", None, change("d['dirs'] = [f for f in d['dirs'] if f[0] != '/srv/doc/b-2']")),
                           ("... nor the one that this is in", None, change("d['dirs'] = [f for f in d['dirs'] if f[0] != '/srv/doc']")),
                           ("a file where a folder should be", lambda m: write(m.at + "/srv", ""), ""), ("a link there", lambda m: os.symlink("opt", m.at + "/srv"), ""),
                           ("a link that leads elsewhere here", lambda m: (os.unlink(m.at + "/programs"), os.symlink("etc", m.at + "/programs")), ""),
                           ("a folder instead of a link", lambda m: (os.unlink(m.at + "/programs"), os.mkdir(m.at + "/programs")), ""),
                           ("a group with another number", lambda m: write(m.at + "/etc/group", "root:x:0:\ngames:x:36:\n"), ""), ("a group that isn't here", lambda m: write(m.at + "/etc/group", "root:x:0:\n"), ""),
                           ("a user with another number", None, change("d['users']['me'] = 1001"))):
        m = mac()
        do and do(m)
        r = m.run("apply", also=also)
        said(r.returncode == 3 and m.old(), f"{what}: it's Portage's, and nothing has changed ({r.stdout.strip()})", r.returncode)
        m.close()
    kept = "f = next(f for f in d['files'] if f['path'].startswith('/srv')); f.update(keep=True, there=True, had=True, was=[f['md5']])"
    for here in (None, "about b\n", "about b, by me\n"):
        m = mac()
        here and write(m.at + "/srv/doc/b-2/README", here)
        r = m.run("apply", also=change(kept))
        said(r.returncode == 3 and m.old() if here and "me" in here else m.new() and m.has("/srv/doc/b-2/README") == "about b\n",
             f"a manual that stays the same, {'and is here' if here and 'me' not in here else 'but was changed here: ' + r.stdout.strip() if here else 'but was left out of the disc: it comes'}", r.returncode, r.stdout)
        m.close()

    # Settings that are changed while it waits for room, or for the next start.
    full = "import errno\nt = I.take\ndef take(s):\n    if s[0] == 'ren' and s[2] == '/etc/b.conf': raise OSError(errno.ENOSPC, 'No space left on device')\n    t(s)\nI.take = take"
    conf, beside = "/etc/b.conf", "/etc/._cfg0000_b.conf"
    answers = "I.subprocess.run = lambda *a, r=I.subprocess.run, **k: {} if a[0][0] == 'portageq' else r(*a, **k)\n"
    for what, do, has, also in (("nobody changes them", lambda m: None, ("new\n", None), ""), ("they're changed", lambda m: write(m.at + conf, "mine\n"), ("mine\n", "new\n"), ""),
                                ("they're changed, and Portage can't be asked", lambda m: write(m.at + conf, "mine\n"), ("mine\n", "new\n"), answers.format("(_ for _ in ()).throw(FileNotFoundError('portageq'))")),
                                ("they're changed, and Portage says nothing", lambda m: write(m.at + conf, "mine\n"), ("mine\n", "new\n"), answers.format("subprocess.CompletedProcess(a, 1, '', '')")),
                                ("they're changed to what the new ones are", lambda m: write(m.at + conf, "new\n"), ("new\n", None), ""),
                                ("they're taken away", lambda m: os.unlink(m.at + conf), (None, "new\n"), ""),
                                ("they're only written again, the same", lambda m: write(m.at + conf, "old\n"), ("new\n", None), "")):
        m = mac()
        codes = [m.run("apply", also=full).returncode]
        do(m)
        codes += [m.run("finish", also=f"{boot}\n{also}{full}").returncode, m.run("finish", also=f"{boot}\n{also}").returncode]
        remembers = m.has("/var/lib/portage/config") or ""
        said(codes[0::2] == [6, 0] and (m.has(conf), m.has(beside)) == has and m.has("/etc/g4linux/revision") == "25\n" and not os.path.exists(m.at + "/etc/._cfg0001_b.conf")
             and (md5(b"new\n") in remembers) == bool(has[1]), f"settings, while it waits for room: {what}", codes, m.has(conf), os.listdir(m.at + "/etc"), remembers)
        m.close()

    # What a release has done to a Mac comes at the end, and may be work for Portage.
    portage = """import fcntl
def after():
    p = subprocess.run([sys.executable, '-c', 'import fcntl, os; f = os.open("/var/db/.pkg.portage_lockfile", os.O_CREAT | os.O_RDWR); fcntl.lockf(f, fcntl.LOCK_EX | fcntl.LOCK_NB)'], stderr=subprocess.PIPE)
    write('/tmp/asked', 'it could' if not p.returncode else 'it was locked')
    r = subprocess.run([sys.executable, '-B', '/tool/test', 'inside', 'waits', '/tool/g4-update-image'], stdout=subprocess.PIPE, text=True, env=os.environ | {'ALSO': WAITS})
    write('/tmp/waits', f'{r.returncode} {r.stdout.strip()}')
I.after = after
"""
    for how, waits in (("as it's put in place", ""), ("as a start finishes it", boot)):
        m = mac()
        also = portage.replace("WAITS", repr(waits))
        r = m.run("apply", also=cut(3) if waits else also)
        if waits:
            r = m.run("finish", also=boot + "\n" + also)
        said(m.new() and m.has("/tmp/asked") == "it could", f"what a release does at the end may have Portage remove a package, {how}", m.has("/tmp/asked"), r.stdout)
        said(m.has("/tmp/waits") == "3 an update is being installed", f"... and nobody else begins meanwhile: {m.has('/tmp/waits')}")
        m.close()

    # Somebody else's emerge.
    for args, where, right in ((["emerge", "games/tux"], "/", False), (["bash", "g4", "install", "tux"], "/", False), (["emerge", "games/tux"], "/srv", True), (["bash", "g4", "status"], "/", True)):
        for late in (False, True):
            m = mac()
            os.makedirs(m.at + "/srv/usr", exist_ok=True)
            start = f"import types\np = subprocess.Popen(['/usr/bin/python3', '-c', 'import os, sys, time; os.chroot(sys.argv[1]); print(1, flush=True); time.sleep(99)', {where!r}, *{args!r}], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL); p.stdout.readline()\n"
            also = "p = None\n" + (unpacked.format("\n    " + "\n    ".join(start.strip().splitlines())) if late else start)
            r = m.run("apply", also=also)
            subprocess.run(["pkill", "-f", "time.sleep.99.*(tux|status)"])
            said((not r.returncode and m.new()) if right else r.returncode == 3 and m.old(),
                 f"\"{' '.join(args)}\" {'begins as it is unpacked' if late else 'runs'}{', of another system' * (where != '/')}: {'nothing to do with it' if right else r.stdout.strip()}", r.returncode, r.stdout)
            m.close()

    # What was fetched for it goes with the next start.
    m = mac()
    m.run("apply", also=cut(3))
    write(m.at + "/var/cache/g4linux/update/image/x.data", "much")
    m.run("finish", also=boot + "\nI.at_start = True")
    said(m.new() and not os.path.exists(m.at + "/var/cache/g4linux/update/image"), "a start that finishes one clears away what was fetched for it")
    m.close()

    # GRUB's menu.
    real = "/stubs/grub-mkconfig"
    for what, stub in (("can't be made", "#!/bin/sh\necho 'no disk' >&2; exit 1\n"), ("is only half there", "#!/bin/bash\n/stubs/really \"$@\"; head -c 900 \"$2\" > /tmp/half; cat /tmp/half > \"$2\"\n"),
                       ("doesn't have the new kernel", "#!/bin/bash\n/stubs/really \"$@\"; sed -i /r25/d \"$2\"\n"), ("is empty", "#!/bin/sh\n: > \"$2\"\n"),
                       ("says nothing after root=", "#!/bin/bash\n/stubs/really \"$@\"; sed -i 's/root=[^ ]*/root=/' \"$2\"\n"), ("names the disk another way", "#!/bin/bash\n/stubs/really \"$@\"; sed -i 's/root=[^ ]*/root=sda3/' \"$2\"\n"),
                       ("has no root= for the new kernel", "#!/bin/bash\n/stubs/really \"$@\"; sed -i '/r25/s/root=[^ ]*//' \"$2\"\n")):
        m = mac()
        os.rename(m.at + real, m.at + "/stubs/really"), write(m.at + real, stub, 0o755)
        menu = m.has("/boot/grub/grub.cfg")
        r = m.run("apply")
        said(not r.returncode and m.new("r17 r24 r25", "24") and r.stdout.count("stays as it was") == 2 and m.has("/boot/grub/grub.cfg") == menu and os.listdir(m.at + "/boot/grub") == ["grub.cfg"]
             and os.path.exists(f"{m.at}/var/db/pkg/{K}-7.3.9-r24"), f"GRUB's new menu {what}, asked twice: it's not yet update 25 ({r.stdout.strip().splitlines()[-1:]})", r.returncode, r.stdout, m.kernels(), os.listdir(m.at + "/boot/grub"))
        m.close()
    m = mac()
    os.rename(m.at + real, m.at + "/stubs/really"), write(m.at + real, "#!/bin/sh\necho 'a mistake in /etc/default/grub' >&2; exit 1\n", 0o755)
    r = m.run("apply", also="I.after = lambda: os.rename('/stubs/really', '/stubs/grub-mkconfig')")
    said(not r.returncode and m.new() and r.stdout.count("stays as it was") == 1, "... and once the settings are those of this update it can be: all is as it should be", r.stdout, m.kernels())
    m.close()
    m = mac()
    os.rename(m.at + real, m.at + "/stubs/really"), write(m.at + real, "#!/bin/bash\n[ -e /tmp/room ] || head -c 99M /dev/zero > /filler 2> /dev/null\nexec /stubs/really \"$@\"\n", 0o755)
    menu = m.has("/boot/grub/grub.cfg")
    codes = [m.run("apply").returncode, *(m.run("finish", also=boot).returncode for _ in range(7))]
    was = m.kernels(), m.has("/boot/grub/grub.cfg") == menu, m.has("/etc/g4linux/revision"), json.loads(m.has(HOME + "/journal").splitlines()[0])["state"]
    os.unlink(m.at + "/filler"), write(m.at + "/tmp/room", "")
    r = m.run("finish", also=boot)
    said(codes == [6] * 8 and was == ("r17 r24 r25", True, "24\n", "menu") and not r.returncode and m.new(), "there's no room for it: it waits, eight times, and with room it's made", codes, was, r.stdout, m.kernels())
    m.close()
    # (With these the menu starts r24 for good: the new one names it too, so it stays.)
    chosen = lambda how: "#!/bin/bash\n/stubs/really \"$@\"; " + how + "\n"
    for what, how, env in (("by its entry's name", """sed -i "1s/.*/set default='gnulinux-7.3.9-g4linux-r24'/" "$2\"""", ""),
                           ("as what was saved", """sed -i '1s/.*/set default="${saved_entry}"/' "$2\"""", "saved_entry=a menu>gnulinux-7.3.9-g4linux-r24\n"),
                           ("for the next start only", """sed -i '1s/.*/set default="${next_entry}"/' "$2\"""", "next_entry=G4 Linux, vmlinux-7.3.9-g4linux-r24\n"),
                           ("by a number", """sed -i '1s/.*/set default="1"/' "$2\"""", "")):
        m = mac()
        os.rename(m.at + real, m.at + "/stubs/really"), write(m.at + real, chosen(how), 0o755)
        env and write(m.at + "/boot/grub/grubenv", "# GRUB Environment Block\n" + env)
        r = m.run("apply")
        said(not r.returncode and m.new("r17 r24 r25"), f"GRUB starts r24, {what}: {r.stdout.strip()}", r.returncode, m.kernels())
        m.close()
    m = mac()
    write(m.at + "/boot/grub/grubenv", "# GRUB Environment Block\nsaved_entry=gnulinux-7.3.9-g4linux-r24\n")
    r = m.run("apply")
    said(not r.returncode and m.new(), "GRUB once was told to start r24, and doesn't go by that any more: it goes", r.stdout, m.kernels())
    m.close()
    m = mac()
    os.unlink(m.at + "/boot/grub/grub.cfg")
    r = m.run("apply")
    said(not r.returncode and m.new() and not os.path.exists(m.at + "/boot/grub/grub.cfg"), "a Mac without GRUB: none is made, and r24 goes, as with Portage", r.stdout, m.kernels())
    m.close()


# ---- The list ----
def list_of(W, _):
    import bz2
    at = f"{W}/list"

    def system(name, update, manual, step="", phases="postinst", readable=True, owner=0):
        r = f"{at}/{name}"
        files = {"/lib/p/tool": manual, "/usr/share/doc/p-1/README": manual, "/usr/share/locale/de/LC_MESSAGES/p.mo": "wie immer", "/usr/share/p/data": "as ever"}
        write(f"{r}/etc/g4linux/revision", update), write(f"{r}/etc/passwd", "root:x:0:0::/:\n"), write(f"{r}/etc/group", "root:x:0:\ngames:x:35:\n")
        os.makedirs(f"{r}/usr/lib/p"), os.symlink("usr/lib", f"{r}/lib")
        for p, b in files.items():
            write(r + p, b), os.utime(r + p, (1000, 1000))
        os.chmod(f"{r}/usr/share/doc/p-1", 0o2750), os.chown(f"{r}/usr/share/doc/p-1", 0, owner or 35)
        db = f"{r}/var/db/pkg/a/p-1"
        dirs = "".join(f"dir {d}\n" for d in ("/lib", "/lib/p", "/usr", "/usr/share", "/usr/share/doc", "/usr/share/doc/p-1", "/usr/share/locale/de/LC_MESSAGES", "/usr/share/p"))
        for k, v in dict(BUILD_TIME=update, SLOT="0", COUNTER="1", CONTENTS=dirs + "".join(f"obj {p} {md5(b.encode())} 1000\n" for p, b in files.items())).items():
            write(f"{db}/{k}", v)
        phases and write(f"{db}/DEFINED_PHASES", phases + "\n")
        readable and write(f"{db}/environment.bz2", bz2.compress(b"declare x=1\n" + step.encode()))
        return r

    def made(**k):
        shutil.rmtree(at, ignore_errors=True)
        r = subprocess.run([sys.executable, "-B", os.path.join(INSTALLER, "../forge/update-image.py"), system("before", "24", "old", phases="-"), system("after", "25", "new", **k), f"{at}/out", "--release", "2027",
                            "--revision", "25", "--from", "24", "--flavour", "up"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        return r, None if r.returncode else json.loads(subprocess.run(["zstd", "-dqc", f"{at}/out/{NAME}.list"], stdout=subprocess.PIPE).stdout)
    r, d = made(phases="-")
    if not d:
        return said(False, "a list is made", r.stdout)
    has = {f["path"]: f for f in d["files"]}
    dirs = {f[0]: f[1:] for f in d["dirs"]}
    said(all(os.path.dirname(p) in {"/", *dirs} for p in (*has, *dirs)) and dirs["/usr/share/doc/p-1"] == [0o2750, 0, 35] and "/usr/share/locale" in dirs and not any(p.startswith("/lib") for p in (*has, *dirs)),
         f"it names every folder a file is in, those that were there before too, and those that no package names: {len(dirs)}", dirs)
    said(d["links"] == {"/lib": "/usr/lib"} and d["users"] == {"root": 0} and d["groups"] == {"root": 0, "games": 35}, f"... the links that lead there, and whose all that is: {d['links']}, {d['users']}, {d['groups']}")
    kept = {p: "n" in f for p, f in has.items() if f.get("keep")}
    said(kept == {"/usr/share/locale/de/LC_MESSAGES/p.mo": True, "/usr/share/p/data": False}, "of what stays the same it has only what the discs leave out", kept)
    r, d = made(phases="-", owner=77)
    said(r.returncode == 3 and "group 77 has no name" in r.stdout, f"a group without a name: {r.stdout.strip().splitlines()[-1]}", r.returncode)
    step = lambda *lines: "pkg_postinst () \n{ \n" + "".join(f"    {l}\n" for l in lines) + "}\n"
    for lines in (("xdg_pkg_postinst;", "elog 'a; b && c' \"d | e; ${PN}\" f\\;g"), ("elog \"one", "  two && three\";", "optfeature a b/c"), ("elog one \\", "  two",)):
        r, d = made(step=step(*lines))
        said(bool(d), f"a step that it knows: {' / '.join(lines)}", r.stdout)
    for lines in (("rm -rf /foo",), ("elog hello && rm -rf /foo",), ("elog \"$(rm /foo)\"",), ("elog \"`rm /foo`\"",), ("elog \"don't $(rm /foo) 'you'\"",), ("elog hello; rm /foo",), ("elog hello || rm /foo",), ("elog hello | sh",),
                  ("elog hello & rm /foo",), ("elog hello > /etc/foo",), ("elog <(rm /foo)",), ("elog hello", "elog <<EOF", "EOF", "useradd foo"), ("IFS= rm /foo",), ("! elog hello",), ("if elog hello; then", "elog you;", "fi")):
        r, d = made(step=step(*lines))
        said(r.returncode == 3 and "pkg_postinst" in r.stdout and "aren't known here" in r.stdout, f"no image, for a step with more to it: {' / '.join(lines)}", r.returncode, r.stdout)
    r, d = made(step=step("elog hello", "elog <<EOF").replace("}\n", "") + "}\nEOF\n    useradd foo\n}\n")
    said(r.returncode == 3, "... or one whose text has a } where a step ends", r.returncode, r.stdout)
    for what, k in (("it says it has one, and none is there", {}), ("... nor anything of its steps", dict(readable=False)), ("it doesn't say which it has", dict(phases=""))):
        r, d = made(**k)
        said(r.returncode == 3 and "can't be read" in r.stdout, f"no image, for a package whose steps aren't sure: {what}", r.returncode, r.stdout)
    shutil.rmtree(at)


# ---- What the program of an earlier update wrote ----
OWN = ("/usr", "/proc", "/dev", "/tool", "/stubs", "/tmp", "/run", "/lost+found", "/var/log", "/var/db/.pkg.portage_lockfile")      # not the Mac's: the VM's, the test's, or of no account
OLDEN = 10**18                                              # (2001. A file's time before that is one it was given; any other is when this ran)


def tree(at, texts):
    """All there is on this small Mac: {path: [kind, mode, user, group, time, contents]}. TEXTS gets the contents, by their MD5; of a kernel it's its name."""
    out, first, kernels = {}, {}, {md5(kernel(r)): r for r in ("r17", "r24", "r25")}
    for d, dirs, files in os.walk(at):
        dirs[:] = sorted(n for n in dirs if f"{d}/{n}"[len(at):] not in OWN)
        for n in sorted([*files, *dirs]):
            p = f"{d}/{n}"
            r, s = p[len(at):], os.lstat(p)
            if r in OWN or r in ("/bin", "/lib", "/sbin", "/lib64"):
                continue
            kind, what = "dir", None
            if os.path.islink(p):
                kind, what = "link", os.readlink(p)
            elif not os.path.isdir(p):
                kind = "file"
                if s.st_nlink > 1 and s.st_ino in first:
                    kind, what = "same", first[s.st_ino]
                else:
                    first[s.st_ino] = r
                    b = open(p, "rb").read()
                    what = md5(b)
                    texts[what] = {"kernel": kernels[what]} if what in kernels else {"zeros": len(b)} if len(b) > 99 and not b.strip(b"\0") else b.decode("latin-1")
            out[r] = [kind, s.st_mode & 0o7777, s.st_uid, s.st_gid, s.st_mtime_ns, what]
    return out


def plant(at, files, texts):
    """The other way round. What's left to do says which file, made when, it lies beside: here that's another one."""
    for n in os.listdir(at):
        if "/" + n not in OWN and not os.path.islink(f"{at}/{n}"):
            shutil.rmtree(f"{at}/{n}")
    for r, (kind, mode, uid, gid, when, what) in files.items():
        p = at + r
        if kind == "dir":
            os.mkdir(p)
        elif kind == "link":
            if not os.path.lexists(p):
                os.symlink(what, p)
        elif kind == "same":
            os.link(at + what, p)
            continue
        else:
            b = texts[what]
            b = b.encode("latin-1") if isinstance(b, str) else kernel(b["kernel"]) if "kernel" in b else bytes(b["zeros"])
            assert md5(b) == what, f"{r} can't be made as it was"
            write(p, b)
        os.chown(p, uid, gid, follow_symlinks=False)
        kind == "link" or os.chmod(p, mode)
        os.utime(p, ns=(when, when), follow_symlinks=False)
    os.makedirs(f"{at}/var/log", exist_ok=True)


def journal(at, change=lambda j: None):
    """What's left to do there, CHANGEd. (The way the file itself is written, one line and its sum, has no number.)"""
    f = f"{at}/var/lib/g4linux/image/journal"
    j = json.loads(open(f).readline())
    change(j)
    s = os.stat(f"{at}/var/lib/g4linux/image/packages")
    j["place"] = [s.st_ino, int(s.st_ctime)]
    t = json.dumps(j)
    write(f, f"{t}\n{hashlib.sha256(t.encode()).hexdigest()}\n", 0o600)
    return j


def like(j):
    """What a program has to know of a journal: its keys, its kinds of steps and how many words each has, the kinds of new files, the lists."""
    steps = j["steps"] + [s for o in j["old"] for s in o["steps"]]
    return dict(format=j["format"], keys=sorted(j), old=sorted({k for o in j["old"] for k in o}), kernel=sorted(j["kernel"]), steps=sorted({f"{s[0]} {len(s)}" for s in steps}),
                files=sorted({s[1][0] for s in j["steps"] if s[0] in ("ren", "entry")}), lists=sorted(j["lists"]), first=sorted(j["first"]))


# (The lists are the VM's own programs' work. That the program knows each by its name, and does each, is all there is to see here.)
MAKES = "def make_list(h):\n    I.LISTS[h]\n    write('/var/lib/made/' + h, 'made\\n')\nI.make_list = make_list\n"
STEP = "t = I.take; c = [0]\ndef take(s):\n    c[0] += 1\n    c[0] < {} or os._exit(9)\n    t(s)\nI.take = take"
STATE = "w = I.write_journal\ndef write_journal(j, *a):\n    w(j, *a)\n    j['state'] != {!r} or os._exit(9)\nI.write_journal = write_journal"
PLACES = (("nothing is in its place yet", STEP.format(1)), ("the folders are made, and some of the files are in", STEP.format(9)),
          ("half of the files are in", "t = I.take\ndef take(s):\n    s[0] != 'del' or os._exit(9)\n    t(s)\nI.take = take"),
          ("a package's old entry is gone, and the new one isn't there", "u = I.unentry\ndef unentry(c):\n    u(c); c != 'c/d-1' or os._exit(9)\nI.unentry = unentry"),
          ("all of it is in, GRUB's menu isn't made", STATE.format("menu")), ("GRUB's menu is made, the old kernel is still there", STATE.format("kernels")), ("the lists aren't made", STATE.format("lists")))


def kept(W, a):
    def mac(rich=False):
        m = Mounted(shutil.copyfile(f"{W}/disk", f"{W}/now"), f"{W}/mac", "-o", "loop")
        if rich:
            r = m.run("richer", lists=json.dumps(rich))
            assert not r.returncode, r.stdout
        return m
    lists = re.findall(r'^    "(\w+)": ', re.search(r"^LISTS = \{\n.*?^\}", open(W + "/tool/g4-update-image").read(), re.S | re.M)[0], re.M)
    whole = lambda v: v and [*v[:4], v[4] if v[0] != "dir" else None, v[5]]
    ended = lambda t: {r: whole([*v[:4], v[4] if v[4] < OLDEN else None, v[5]]) for r, v in t.items()}

    if a.keep:
        texts, places = {}, []
        for what, cut in PLACES:
            m = mac(lists)
            r = m.run("apply", also=MAKES + cut)
            assert r.returncode == 9, f"{what}: {r.returncode} {r.stdout}"
            places.append((what, tree(m.at, texts)))
            m.close()
        m = mac(lists)
        r = m.run("apply", also=MAKES)
        assert not r.returncode and not r.stdout, f"{r.returncode} {r.stdout}"
        end = ended(tree(m.at, texts))
        m.close()
        # (A line for each file, so that a change can be read.)
        rows = lambda t: "{\n" + ",\n".join(f"   {json.dumps(r)}: {json.dumps(v)}" for r, v in t.items()) + "}"
        with open(a.keep, "w") as f:
            f.write('{"places": {\n' + ",\n".join(f"  {json.dumps(what)}: {rows(t)}" for what, t in places) + '},\n"end": ' + rows(end) + ',\n"contents": ' + rows(texts) + "}\n")
        return said(True, f"written: {a.keep}, {len(places)} places, {os.path.getsize(a.keep) >> 10} KB")

    seen = []
    for name in sorted(glob.glob(os.path.join(os.path.dirname(HERE), "update-image-journal-*.json"))):
        k, short = json.load(open(name)), os.path.basename(name)
        for n, (what, files) in enumerate(k["places"].items()):
            m = mac()
            plant(m.at, files, k["contents"])
            j = journal(m.at)
            if not n:
                seen.append(like(j))
            r = m.run("finish", also=MAKES + "I.at_start = True")
            now, end = ended(tree(m.at, {})), k["end"]
            wrong = [f"\n   {p}: {now.get(p)}, not {end.get(p)}" for p in sorted(now.keys() | end.keys()) if now.get(p) != end.get(p)]
            said(not r.returncode and r.stdout == "The update that was cut off is finished.\n" and not wrong, f"{short}, {what}: it's finished, and all is as by the program that wrote it", r.returncode, r.stdout, *wrong[:12])
            m.close()
            # A number that isn't known, as a start finds it, and as g4-update does in the start it was cut off in.
            for how, same in (("a start", False), ("g4-update", True)):
                m = mac()
                plant(m.at, files, k["contents"])
                other = j["format"] + 90
                journal(m.at, lambda j: (j.update(format=other), j.pop("state"), j.update(steps="something else")))
                was, texts = tree(m.at, {}), {}
                r = m.run("waits" if same else "finish", also=MAKES + (f"I.this_start = lambda: {j['start']!r}" if same else ""))
                now = tree(m.at, texts)
                log = "".join(open(f).read().strip() for f in glob.glob(m.at + "/var/log/g4-update.log"))
                its = lambda p: p.startswith("/var/lib/g4linux/image")
                changed = [p for p in sorted(now.keys() | was.keys()) if whole(now.get(p)) != whole(was.get(p)) and not its(p)]
                left = texts.get((now.get("/var/lib/g4linux/image-packages") or [None])[-1], "").split()
                said(r.returncode == same and "can't be finished this way" in r.stdout and f"written another way ({other})" in log and not changed and "/var/lib/g4linux/image" not in now and "a/b-2" in left and "c/d-1" in left,
                     f"... with a number that isn't known, {how} finds it: nothing is changed, and it's Portage's ({log.split(': ', 1)[-1][:-1]})", r.returncode, r.stdout, log, changed, left)
                m.close()
    m = mac(lists)
    r = m.run("apply", also=MAKES + STEP.format(1))
    new = like(journal(m.at))
    m.close()
    current = [s for s in seen if s["format"] == new["format"]]
    differs = [f"\n   {k}: {new[k]}, not {s[k]}" for s in current for k in new if new[k] != s[k]]
    said(new in seen, f"what the program writes now is like the one that's kept with its number, {new['format']}" if new in seen else
         "what the program writes isn't like the one that's kept: look beside JOURNAL whether its number has to go up, and keep one of these too (--keep)", *differs)
    knows = {s.split()[0] for s in new["steps"]}
    takes = set(re.findall(r'^    (?:el)?if what == "(\w+)":', open(W + "/tool/g4-update-image").read(), re.M))
    said(knows == takes and set(new["files"]) == set("dnlks"), f"every kind of step is in it ({' '.join(sorted(takes))}), and every kind of new file", takes ^ knows, new["files"])


# ---- g4 and g4-update ----
def g4(W, _):
    import http.server
    import threading
    g, u = open(INSTALLER + "/g4").read(), open(INSTALLER + "/g4-update").read()
    # g4: what each answer means.
    ask = re.search(r"^no_update_half_way\(\) \{.*?^\}", g, re.S | re.M)[0].replace("/usr/libexec/g4linux/g4-update-image", f"{W}/tool/answers").replace("/var/lib/g4linux/image", f"{W}/there")
    os.makedirs(f"{W}/there")
    for code, install, remove in ((0, "restart the Mac first, to finish the", "restart the Mac first, to finish the"), (1, "", ""), (3, "is being installed", "is being installed"), (5, "restart the Mac first", ""),
                                  (6, "isn't enough room", ""), (126, "", ""), (127, "", "")):
        write(f"{W}/tool/answers", f"#!/bin/sh\nexit {code}\n", 0o755)
        came = [subprocess.run(["bash", "-c", f'set -uo pipefail; die() {{ echo "$*"; exit 1; }}\n{ask}\nno_update_half_way {w} && echo goes on'], stdout=subprocess.PIPE, text=True).stdout.strip() for w in ("install", "remove")]
        said(all((words in c if words else c == "goes on") for c, words in zip(came, (install, remove))), f"the answer is {code}. install: {came[0]}; remove: {came[1]}")
    held = re.search(r"^\t\t# \(An update that waits for room.*?^\t\tdone$", g, re.S | re.M)[0].replace("/var/lib/g4linux/image", f"{W}/there")
    for atoms, stays in (("a/b-c a/b", "a/b"), ("a/b-c a/bXc", ""), ("games/tux+", "games/tux+")):
        write(f"{W}/there/packages", "a/b-1.2\na/b.c-3\ngames/tux+-2-r1\n")
        r = subprocess.run(["bash", "-c", f'die() {{ echo "$*"; exit 1; }}\natoms=({atoms})\n{held}\necho all'], stdout=subprocess.PIPE, text=True).stdout.strip()
        said(r.startswith(f"{stays} is part of the update") if stays else r == "all", f"it waits for room, and somebody removes {atoms}: {r}")
    # g4-update: a big file over a line that breaks, from a server that can go on in the middle, and one that can't.
    whole = re.search(r"^\twhole\(\) \{.*?^\t\}", u, re.S | re.M)[0]
    body = os.urandom(3 * MB)

    class Server(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            asked.append(self.headers.get("Range"))
            at = int(self.headers["Range"][6:-1]) if ranges and self.headers.get("Range") else 0
            if missing:
                return self.send_error(404)
            self.send_response(206 if at else 200)
            if at:
                self.send_header("Content-Range", f"bytes {at}-{len(body) - 1}/{len(body)}")
            self.send_header("Content-Length", str(len(body) - at)), self.end_headers()
            try:
                self.wfile.write(body[at:at + MB] if len(asked) < breaks else body[at:])
            except OSError:                                 # (curl went: it had asked for the middle)
                pass

        def log_message(self, *a):
            pass
    s = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Server)
    threading.Thread(target=s.serve_forever, daemon=True).start()
    for what, ranges, breaks, missing, right in (("breaks twice", True, 3, False, True), ("breaks twice, and the server can't go on in the middle", False, 3, False, True),
                                                 ("always breaks", False, 99, False, False), ("has no such file", True, 0, True, False)):
        asked = []
        r = subprocess.run(["bash", "-c", f'set -uo pipefail\n{whole}\nwhole "$1" "$2" 2>&1', "x", f"http://127.0.0.1:{s.server_port}/f", f"{W}/big"], stdout=subprocess.PIPE, text=True)
        same = os.path.exists(f"{W}/big") and open(f"{W}/big", "rb").read() == body
        said((not r.returncode) == right == same, f"the line {what}: {'all of it is there' if same else 'given up'}, asked for {len(asked)} times ({', '.join(str(x) for x in asked)})", r.returncode, r.stdout)
        subprocess.run(["rm", "-f", f"{W}/big"])
    s.shutdown()


# ---- The power goes ----
def power(W, a):
    rnd = random.Random(a.seed)
    disk, log, now, at, dm = f"{W}/disk", f"{W}/log", f"{W}/now", f"{W}/mac", os.path.basename(W)
    with open(log, "wb") as x:
        x.truncate(1024 * MB)
    m = Mounted(disk, at, "-o", "loop")
    # (Nearly full, so that what's given back is taken at once.)
    s = os.statvfs(at)
    write(f"{at}/filler", os.urandom(s.f_bavail * s.f_frsize - 9 * MB))
    m.close()
    with open(disk, "rb") as f:
        base = f.read()
    loops = [sh("losetup", "-f", "--show", f) for f in (disk, log)]
    churn = None
    try:
        sh("dmsetup", "create", dm, "--table", f"0 {48 * MB // 512} log-writes {loops[0]} {loops[1]}")
        if not os.path.exists(f"/dev/mapper/{dm}"):         # (a /dev that nobody looks after, as in isolate.sh)
            sh("dmsetup", "mknodes", dm)
        m = Mounted(f"/dev/mapper/{dm}", at, "-o", "commit=1")
        churn = subprocess.Popen(["bash", "-c", 'mkdir -p "$1/churn"; n=0; while :; do head -c 200000 /dev/urandom > "$1/churn/$((n++ % 40))" 2> /dev/null; [ $((n % 5)) != 0 ] || sync -f "$1/churn"; for i in 1 2 3 4 5 6; do : > "$1/boot/somebody"; rm "$1/boot/somebody"; sleep 0.003; done; done', "churn", at])
        time.sleep(1)
        r = m.run("apply")
        time.sleep(3)
        churn.kill(), churn.wait()
        churn = None
        if os.path.exists(f"{at}/boot/somebody"):
            os.unlink(f"{at}/boot/somebody")
        print(r.stdout.strip() or "(the image is in place)", f"[{r.returncode}]", flush=True)
        kernels, revision = sorted(f for f in os.listdir(f"{at}/boot") if "vmlinux" in f), open(f"{at}/etc/g4linux/revision").read().strip()
        m.close()
    finally:
        if churn:
            churn.kill(), churn.wait()
            subprocess.run(["umount", "-lR", at])
        subprocess.run(["dmsetup", "remove", dm])
        for l in loops:
            sh("losetup", "-d", l)
    writes = log_of(log)
    os.unlink(log)
    said(not r.returncode and revision == "25" and kernels == ["vmlinux-7.3.9-g4linux-r17", "vmlinux-7.3.9-g4linux-r25"], f"update {revision}, kernels: {' '.join(k[8:] for k in kernels)}")

    def tell(what, seen, wrong, n):
        said(not wrong, f"{what}: {n} places. GRUB starts {', '.join(f'{k} ({v})' for k, v in seen.items())}", *[f"\n   after write {i} of {len(writes)}: {w}" for i, w in wrong[:6]])

    # After each write.
    shutil.copyfile(disk, now)
    with open(now, "wb") as f:
        f.write(base)
    seen, wrong, epochs, last = {}, [], [0], None
    states = {}
    with open(now, "r+b", buffering=0) as f:
        for i, (where, flags, data) in enumerate(writes, 1):
            os.pwrite(f.fileno(), data, where)
            if flags & 3:
                epochs.append(i)
            g, bad = grub(now)
            seen[g] = seen.get(g, 0) + 1
            if bad:
                wrong.append((i, g))
            if g != last:
                states[i] = last = g
    tell("the power goes after each write", seen, wrong, len(writes))

    def disk_at(i, more=()):
        d = bytearray(base)
        for where, _, data in writes[:i] + list(more):
            d[where:where + len(data)] = data
        with open(now, "wb") as f:
            f.write(d)

    # In another order between two flushes: around where what GRUB starts changes, and anywhere.
    seen, wrong = {}, []
    ends = epochs[1:] + [len(writes)]
    near = [k for k in range(len(epochs)) if any(epochs[k] - 60 <= i <= ends[k] + 60 for i in states)]
    for n in range(a.mixed):
        k = rnd.choice(near if n % 2 and near else range(len(epochs)))
        some = [w for w in writes[epochs[k]:ends[k]] if rnd.random() < 0.5]
        rnd.shuffle(some)
        disk_at(epochs[k], some)
        g, bad = grub(now)
        seen[g] = seen.get(g, 0) + 1
        if bad:
            wrong.append((epochs[k], g))
    tell("... with some of the last ones on the disk and others not", seen, wrong, a.mixed)

    # The next start.
    came, wrong = {}, []
    for n in range(a.finish):
        i = rnd.choice(sorted(states)) + rnd.randrange(-20, 20) if n % 2 else rnd.randrange(len(writes))
        disk_at(max(0, min(i, len(writes))))
        starts, _ = grub(now)
        try:
            m = Mounted(now, at, "-o", "loop")
        except subprocess.CalledProcessError:
            wrong.append((i, "the disk can't be mounted"))
            continue
        r = m.run("finish", starts)
        has = lambda p: open(at + p).read().strip() if os.path.exists(at + p) else None
        state = (has("/etc/g4linux/revision"), has("/etc/b.conf"), " ".join(sorted(os.listdir(f"{at}/var/db/pkg/a"))), os.path.exists(f"{at}/var/lib/g4linux/image"))
        kernels = {f[8:] for f in os.listdir(f"{at}/boot") if f.startswith("vmlinux-")}
        entries = {"7.3.9-g4linux-" + e.rsplit("-", 1)[1] for e in os.listdir(f"{at}/var/db/pkg/sys-kernel")}
        m.close()
        g, bad = grub(now)
        is_new = state == ("25", "new", "b-2", False) and g.endswith("r25") and "7.3.9-g4linux-r25" in kernels
        is_old = state == ("24", "old", "b-1", False) and g.endswith("r24")
        what = "the new system" if is_new else "the old one"
        if r.returncode or bad or not (is_new or is_old) or kernels != entries or {starts, RUNS} - kernels:
            wrong.append((i, f"{r.returncode} {r.stdout.strip()} {state} {g} {sorted(kernels)} {sorted(entries)}"))
            what = "neither"
        elif starts.endswith("r24") and is_new:
            what += " (started with r24, which stays)"
        came[what] = came.get(what, 0) + 1
    said(not wrong, f"the next start: {a.finish} places. It's {', '.join(f'{k} ({v})' for k, v in came.items())}", *[f"\n   after write {i}: {w}" for i, w in wrong[:6]])


PARTS = {"doubts": doubts, "list": list_of, "kept": kept, "g4": g4, "power": power}


if __name__ == "__main__":
    sys.exit((inside(*sys.argv[2:]) if sys.argv[1:2] == ["inside"] else main()) or 0)
