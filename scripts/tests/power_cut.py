# SPDX-License-Identifier: GPL-2.0-or-later
"""A small disk (ext4) where the power goes after every single write, and what GRUB finds on it then. (A part of the tests that import it.)

  begin(__file__)                                  as root, with mounts that are nobody else's
  with place("name") as W:                         a folder in memory, gone at the end with whatever is still mounted in it
      make(W, MB)                                  the disk, W/disk
      with Mounted(W + "/disk", W + "/mac") as m:  a small Mac's /, with the VM's own programs in it: m.run("command", ...), m.at its folder
      r = Record(W, work, room, syncs)             what work(m) writes to that disk, write for write (dm-log-writes), while somebody else fills whatever
                                                   room is given back, and makes and removes files in /boot. ROOM: so many MB are free; SYNCS: that
                                                   somebody has all of it written to its place now and then, or leaves it to the system's own time
      r.each(look), r.mixed(look, n, random)       the disk as it was after each write, or with some of the last ones there and others not (as a disk
                                                   may take them between two flushes): look(FILE) says (what it sees, whether that's wrong)
  reads(DISK, PATH)                                a file as GRUB itself finds it (grub-fstest: like GRUB it doesn't look into ext4's journal), or None
"""
import contextlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time

MB = 1 << 20


def sh(*a, **k):
    return subprocess.run(a, check=True, stdout=subprocess.PIPE, text=True, **k).stdout.strip()


def write(p, b, mode=0o644):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f:
        f.write(b if isinstance(b, bytes) else b.encode())
    os.chmod(p, mode)


def begin(me, *programs):
    if missing := [p for p in ("grub-fstest", "mkfs.ext4", "dmsetup", *programs) if not shutil.which(p, path="/usr/bin:/usr/sbin")]:
        print("couldn't run: not here:", *missing)
        sys.exit(2)
    if os.getuid():
        os.execvp("sudo", ["sudo", sys.executable, "-B", me, *sys.argv[1:]])
    if "OWN_VIEW" not in os.environ:
        os.execvpe("unshare", ["unshare", "--mount", "--propagation", "private", sys.executable, "-B", me, *sys.argv[1:]], os.environ | {"OWN_VIEW": "1"})


def can_record():
    return not subprocess.run("modprobe dm-log-writes; dmsetup targets | grep -q ^log-writes", shell=True, stderr=subprocess.PIPE).returncode


@contextlib.contextmanager
def place(name):
    W = tempfile.mkdtemp(prefix=name + ".", dir="/dev/shm")
    os.chmod(W, 0o755)
    try:
        yield W
    finally:
        for l in open("/proc/self/mounts").read().splitlines()[::-1]:
            if l.split()[1].startswith(W + "/"):
                subprocess.run(["umount", "-l", l.split()[1]])
        shutil.rmtree(W)


def make(W, size):
    with open(W + "/disk", "wb") as f:
        f.truncate(size * MB)
    sh("mkfs.ext4", "-q", "-m", "0", "-b", "4096", "-J", "size=4", W + "/disk")


class Mounted:
    BINDS = ("usr", "proc", "dev")

    def __init__(self, device, at, *options):
        self.at = at
        os.makedirs(at, exist_ok=True)
        sh("mount", *(options or ("-o", "loop")), device, at)
        for d in self.BINDS:
            os.makedirs(f"{at}/{d}", exist_ok=True)
            sh("mount", "--bind", "/" + d, f"{at}/{d}")
        for n in ("bin", "lib", "sbin", "lib64"):
            if os.path.islink("/" + n) and not os.path.lexists(f"{at}/{n}"):
                os.symlink(os.readlink("/" + n), f"{at}/{n}")

    def __enter__(self):
        return self

    def __exit__(self, *_):
        for d in (*self.BINDS[::-1], ""):
            for n in range(50):                             # (whoever looks at every new mount in the VM may be at it still)
                if not subprocess.run(["umount", f"{self.at}/{d}".rstrip("/")], stderr=subprocess.PIPE if n < 49 else None).returncode:
                    break
                time.sleep(0.2)
            else:
                sys.exit(f"{self.at}/{d} is still in use")

    def run(self, *command, **env):
        return subprocess.run(["chroot", self.at, *command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                              env={"PATH": "/stubs:/usr/bin:/usr/sbin", "LC_ALL": "C.UTF-8"} | env)

    def fill(self, blocks):
        """The disk is full, but for so many blocks of 4 KB."""
        s = os.statvfs(self.at)
        write(self.at + "/filler", b"")
        with open(self.at + "/filler", "wb") as f:
            left = (s.f_bavail - blocks) * 4096
            while left > 0:
                try:
                    left -= f.write(os.urandom(min(left, MB)))
                    f.flush()
                except OSError:
                    break
        os.sync()


def reads(disk, path):
    r = subprocess.run(["grub-fstest", disk, "cat", path], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return r.stdout if not r.returncode and not r.stderr else None


CHURN = """mkdir -p "$1/churn"; n=0
while :; do
	head -c 200000 /dev/urandom > "$1/churn/$((n++ % 40))" 2> /dev/null; [ -z "$2" ] || [ $((n % 5)) != 0 ] || sync -f "$1/churn"
	for i in 1 2 3 4 5 6; do : > "$1/boot/somebody"; rm "$1/boot/somebody"; sleep 0.003; done
done"""


class Record:
    def __init__(self, W, work, room, syncs):
        self.now, log, dm = W + "/now", W + "/log", os.path.basename(W)
        disk = shutil.copyfile(W + "/disk", W + "/recorded")
        with Mounted(disk, W + "/mac") as m:
            m.fill(room * MB // 4096)
        with open(disk, "rb") as f:
            self.base = f.read()
        with open(log, "wb") as f:
            f.truncate(1024 * MB)
        loops, churn = [sh("losetup", "-f", "--show", f) for f in (disk, log)], None
        try:
            sh("dmsetup", "create", dm, "--table", f"0 {len(self.base) // 512} log-writes {loops[0]} {loops[1]}")
            if not os.path.exists(f"/dev/mapper/{dm}"):     # (a /dev that nobody looks after, as in isolate.sh)
                sh("dmsetup", "mknodes", dm)
            try:
                with Mounted(f"/dev/mapper/{dm}", W + "/mac", "-o", "commit=1") as m:
                    churn = subprocess.Popen(["bash", "-c", CHURN, "churn", m.at, "often" if syncs else ""])
                    try:
                        time.sleep(1)
                        self.result = work(m)
                        time.sleep(3)
                    finally:
                        churn.kill(), churn.wait()
            except BaseException:
                subprocess.run(["umount", "-lR", W + "/mac"])
                raise
        finally:
            subprocess.run(["dmsetup", "remove", dm])
            for l in loops:
                sh("losetup", "-d", l)
        self.writes = []
        with open(log, "rb") as f:
            magic, version, count, size = struct.unpack("<QQQI", f.read(28))
            assert magic == 0x6A736677736872 and version == 1, "no log"
            f.seek(size)
            for _ in range(count):
                head = f.read(size)
                sector, n, flags, _ = struct.unpack("<QQQQ", head[:32])
                if flags & 12:                              # (a discard, a mark: nothing follows)
                    assert not flags & 4, "discards aren't expected here"
                    continue
                self.writes.append((sector * size, flags, f.read(n * size)))
        os.unlink(log), os.unlink(disk)
        self.epochs = [0] + [i for i, w in enumerate(self.writes, 1) if w[1] & 3]
        self.changes = []

    def disk(self, i, more=()):
        """The disk after write I, and with MORE of them."""
        d = bytearray(self.base)
        for where, _, data in self.writes[:i] + list(more):
            d[where:where + len(data)] = data
        with open(self.now, "wb") as f:
            f.write(d)
        return self.now

    def each(self, look):
        seen, wrong, last = {}, [], None
        self.disk(0)
        with open(self.now, "r+b", buffering=0) as f:
            for i, (where, _, data) in enumerate(self.writes, 1):
                os.pwrite(f.fileno(), data, where)
                what, bad = look(self.now)
                seen[what] = seen.get(what, 0) + 1
                if bad:
                    wrong.append((i, what))
                if what != last:
                    self.changes.append(i)
                    last = what
        return seen, wrong

    def mixed(self, look, n, random):
        """(Half of the N places are near those where what LOOK saw changed.)"""
        seen, wrong, ends = {}, [], self.epochs[1:] + [len(self.writes)]
        near = [k for k in range(len(ends)) if any(self.epochs[k] - 60 <= i <= ends[k] + 60 for i in self.changes)]
        for i in range(n):
            k = random.choice(near if i % 2 and near else range(len(ends)))
            some = [w for w in self.writes[self.epochs[k]:ends[k]] if random.random() < 0.5]
            random.shuffle(some)
            what, bad = look(self.disk(self.epochs[k], some))
            seen[what] = seen.get(what, 0) + 1
            if bad:
                wrong.append((self.epochs[k], what))
        return seen, wrong
