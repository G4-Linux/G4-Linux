#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# kernel/patches/linux/0131: a Mac's disk whose second header (at its end, a copy of the first) is missing or
# damaged is opened, to be read only, and nothing is ever written to it. On an image made by a Mac
# (hfsplus-forks/mac.img.xz), on copies that are damaged here.
#   sudo scripts/tests/hfsplus-second-header.sh [IMAGE...]      the running kernel (on a G4: big-endian)
#   scripts/tests/hfsplus-second-header.sh LINUX HFSPLUS.KO [IMAGE...]
#                                       LINUX, a user-mode build with HOSTFS and BLK_DEV_LOOP: no root needed
# IMAGE: more images of whole HFS+ volumes, tried as they are, with the second header gone, and nothing else.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
if [ "${1:-}" = --inside ]; then            # the first program of the user-mode Linux
	export PATH=/usr/sbin:/usr/bin:/sbin:/bin
	mount -t proc proc /proc; mount -t sysfs sys /sys; mount -t devtmpfs dev /dev; mount -t tmpfs -o size=400m tmpfs /mnt
	echo 7 > /proc/sys/kernel/printk
	insmod "$2" || echo "FAIL  the module isn't loaded"
	shift 2; T=/mnt
	for a; do shift; case $a in console=*) ;; *) set -- "$@" "$a" ;; esac; done      # (the kernel adds a word of its own)
elif [ -n "${1:-}" ] && [ -x "$1" ]; then
	T=$(mktemp -d /var/tmp/hfsplus-second.XXXXXX) || exit 1; trap 'rm -r "${T:?}"' EXIT
	cp "$HERE/hfsplus-second-header.sh" "$T/run.sh"; mkdir "$T/hfsplus-forks"; cp "$HERE/hfsplus-forks/mac.img.xz" "$T/hfsplus-forks/"
	linux=$1 ko=$(realpath "$2"); shift 2; more=(); for i; do more+=("$(realpath "$i")"); done
	timeout 300 "$linux" mem=768M root=/dev/root rootfstype=hostfs rootflags=/ ro con=null con0=fd:0,fd:1 \
		uml_dir="$T" init=/bin/bash -- "$T/run.sh" --inside "$ko" ${more[@]+"${more[@]}"} < /dev/null 2>&1 | tr -d '\r' > "$T/all"
	grep -a '^PASS\|^FAIL\|^==\|panic\|Oops\|BUG\|WARNING' "$T/all"; [ -z "${SHOW:-}" ] || grep -a hfsplus: "$T/all"
	grep -q '^== .* 0 failed' "$T/all" && ! grep -qa 'panic\|Oops\|BUG:\|WARNING:' "$T/all"; exit
else
	[ "$(id -u)" = 0 ] || { echo "run as root"; exit 1; }
	T=$(mktemp -d /var/tmp/hfsplus-second.XXXXXX) || exit 1
	trap 'mountpoint -q "$T/m" && umount "$T/m"; rm -r "${T:?}"' EXIT
fi
mkdir "$T/m"; xz -dc "$HERE/hfsplus-forks/mac.img.xz" > "$T/mac.img"
python3 -I - "$T" "$@" <<'P'
import errno, fcntl, hashlib, os, platform, random, struct, subprocess, sys
T, more, ok, bad = sys.argv[1], sys.argv[2:], 0, 0
M, DEV = T + "/m", T + "/try.img"
def check(what, good, saw=""):
    global ok, bad
    ok, bad = ok + bool(good), bad + (not good)
    print("PASS " if good else "FAIL ", what, "" if good else "(%s)" % (saw,), flush=True)
def sh(*a):
    r = subprocess.run(a, capture_output=True, text=True)
    return r.returncode, (r.stdout + r.stderr).strip()
def kernel():                       # what the driver has said so far
    return [l for l in sh("dmesg")[1].split("\n") if "hfsplus:" in l]
def sum_of(f):
    h = hashlib.sha256()
    with open(f, "rb") as x:
        while b := x.read(1 << 20):
            h.update(b)
    return h.hexdigest()
def tree():                         # everything there is to read
    out = {}
    for d, ds, fs in os.walk(M):
        for f in fs:
            p = os.path.join(d, f)
            try:
                out[p] = sum_of(p) if not os.path.islink(p) else os.readlink(p)
            except OSError as e:
                out[p] = errno.errorcode[e.errno]
        for x in ds:
            out[os.path.join(d, x)] = "folder"
    return out
def write():                        # "ok", or why not
    try:
        with open(M + "/new file", "w") as f:
            f.write("x")
        os.unlink(M + "/new file")
        return "ok"
    except OSError as e:
        return errno.errorcode[e.errno]
def mounted():
    return [l.split()[3].split(",")[0] for l in open("/proc/mounts") if l.split()[1] == M]
def image(data):
    with open(DEV, "wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
def header(data, end=False):        # where a volume's first or second header begins
    return len(data) - 1024 if end else 1024
def put(data, at, what):
    return data[:at] + what + data[at + len(what):]
def journaled(data):                # as macOS leaves a disk: journaled, and mounted by the journal last
    a = struct.unpack(">I", data[1028:1032])[0] | 0x2000
    return put(data, 1028, struct.pack(">I4s", a, b"HFSJ"))
def map_of(data, blocks):           # the volume as the one partition of a disk with Apple's partition map
    er = struct.pack(">2sHI", b"ER", 512, 64 + len(data) // 512).ljust(512, b"\0")
    pm = struct.pack(">2sHIII32s32s", b"PM", 0, 1, 64, blocks, b"stick", b"Apple_HFS").ljust(512, b"\0")
    return (er + pm).ljust(64 * 512, b"\0") + data
mount = lambda *o: sh("mount", "-i", "-t", "hfsplus", "-o", ",".join(("loop",) + o), DEV, M)

def opens(name, data, files, options=()):   # it opens to be read only, says so once, and stays as it was
    image(data)
    was, said = sum_of(DEV), len(kernel())
    r = mount(*options)
    new = kernel()[said:]
    check(name + ": opens", r[0] == 0, r[1])
    if r[0]:
        return
    check("  to be read only", mounted() == ["ro"] and write() == "EROFS", (mounted(), write()))
    check("  with one line that says so", len(new) == 1 and "invalid secondary volume header, mounting read-only" in new[0], new)
    check("  every file is there, as it was", tree() == files, set(tree().items()) ^ set(files.items()))
    for o in "remount,rw", "remount,rw,force":
        said = len(kernel())
        r = sh("mount", "-i", "-o", o, M)
        check("  %s: stays read only, and says so" % o, mounted() == ["ro"] and write() == "EROFS" and any("leaving read-only" in l for l in kernel()[said:]), (r, mounted(), write()))
    d = os.open(M, os.O_RDONLY)     # (the one that marks a folder to start a Mac from: it changes both headers, in memory)
    try:
        fcntl.ioctl(d, 0x20006880 if platform.machine().startswith("ppc") else 0x6880)
    except OSError:
        pass
    os.close(d)
    sh("sync")
    r = sh("umount", M)
    check("  not one byte of it has changed", r[0] == 0 and sum_of(DEV) == was, r[1])
def fails(name, data, options=()):
    image(data)
    was, r = sum_of(DEV), mount(*options)
    check(name + ": doesn't open", r[0] != 0 and not mounted(), mounted())
    if mounted():
        sh("umount", M)
    check("  not one byte of it has changed", sum_of(DEV) == was)

mac = open(T + "/mac.img", "rb").read()
first, second = header(mac), header(mac, True)
junk = random.Random(1).randbytes(1024)
image(mac)
r = mount("ro")
check("the Mac's image, to read", r[0] == 0, r[1])
files = tree()
check("  has files", len(files) > 10, files)
sh("umount", M)

image(mac)                          # what's good is as before: written to, and both headers with it
r = mount()
check("both headers good: opens, to be written to", r[0] == 0 and mounted() == ["rw"] and write() == "ok", (r, mounted()))
sh("umount", M)
now = open(DEV, "rb").read()
check("  and both are there afterwards", now[first:first + 2] == now[second:second + 2] == b"H+" and now[first + 8:first + 12] == b"H+Lx", now[first:first + 12])
image(mac)
loop = sh("losetup", "--show", "-f", DEV)[1]        # (mount's own would be read-only for good)
sh("mount", "-i", "-t", "hfsplus", "-o", "ro", loop, M)
was = mounted()
sh("mount", "-i", "-o", "remount,rw", M)
check("opened to read, then remount,rw: can be written to, as before", was == ["ro"] and mounted() == ["rw"], (was, mounted()))
sh("umount", M)
sh("losetup", "-d", loop)
image(journaled(mac))
said = len(kernel())
r = mount()
check("journaled, both headers good: to be read only, as before", r[0] == 0 and mounted() == ["ro"] and "journaled" in kernel()[-1] and len(kernel()) == said + 1, (r, kernel()[said:]))
sh("umount", M)

gone = put(mac, second, bytes(1024))
opens("the second header is zeros", gone, files)
opens("the same, with -o force", gone, files, ("force",))
opens("the same, journaled, as macOS leaves a stick", put(journaled(mac), second, bytes(1024)), files)
opens("the same, not taken out properly", put(gone, first + 4, struct.pack(">I", struct.unpack(">I", mac[first + 4:first + 8])[0] & ~0x100)), files)
opens("the second header is junk", put(mac, second, junk), files)
opens("the second header is of the other kind (HX)", put(mac, second, b"HX"), files)
opens("a partition larger than its volume", mac + bytes(1 << 20), files)
opens("a partition map that puts the second header behind the disk's end", map_of(mac, len(mac) // 512 + 4096), files)
fails("the first header is zeros", put(mac, first, bytes(512)))
fails("the first header is junk", put(mac, first, junk[:512]))
fails("the first is junk, with -o force", put(mac, first, junk[:512]), ("force",))
fails("both are zeros", put(gone, first, bytes(512)))
fails("the second is gone, and the first says blocks of 3 bytes", put(gone, first + 40, struct.pack(">I", 3)))
fails("the second is gone, and the first has a version of its own", put(gone, first + 2, struct.pack(">H", 99)))
fails("the second is gone, and the list of files is beyond the end", put(gone, first + 272 + 16, struct.pack(">II", 0x7fffff00, 64)))
for f in more:
    data = open(f, "rb").read()
    image(data)
    r = mount("ro")
    check("%s: opens to read" % os.path.basename(f), r[0] == 0, r[1])
    files = tree()
    sh("umount", M)
    opens("  its second header gone", put(data, header(data, True), bytes(1024)), files)
print(f"== {ok} passed, {bad} failed")
sys.exit(bad != 0)
P
r=$?
[ "$T" != /mnt ] || { sync; echo o > /proc/sysrq-trigger; sleep 9; }
exit $r
