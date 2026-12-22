#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# kernel/patches/linux/0022: hfsplus says which files have a resource fork, lists attributes
# by their whole names, and lists a file's Finder info also when it has nothing else. On an
# image made by a Mac (hfsplus-forks/mac.img.xz: a type and creator, forks, both, a hard link,
# a font suitcase that is all fork, a compressed file), on a copy.
#   sudo scripts/tests/hfsplus-forks.sh             the running kernel (on a G4: big-endian)
#   scripts/tests/hfsplus-forks.sh LINUX            LINUX, a user-mode build with HFSPLUS_FS
#                                                   and HOSTFS built in: no root needed
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
if [ "${1:-}" = --inside ]; then            # the first program of the user-mode Linux
	export PATH=/usr/sbin:/usr/bin:/sbin:/bin
	mount -t proc proc /proc; mount -t devtmpfs dev /dev; mount -t tmpfs tmpfs /mnt
	DEV=/dev/ubda M=/mnt/m; mkdir $M
elif [ -n "${1:-}" ]; then
	T=$(mktemp -d /var/tmp/hfsplus-forks.XXXXXX) || exit 1; trap 'rm -r "${T:?}"' EXIT
	cp "$HERE/hfsplus-forks.sh" $T/run.sh; xz -dc "$HERE/hfsplus-forks/mac.img.xz" > $T/img
	timeout 600 "$1" mem=128M root=/dev/root rootfstype=hostfs rootflags=/ ro ubda=$T/img con=null con0=fd:0,fd:1 \
		uml_dir=$T init=/bin/bash -- $T/run.sh --inside < /dev/null 2>&1 | tr -d '\r' | grep -a '^PASS\|^FAIL\|^==\|panic\|Oops' > $T/out
	cat $T/out; grep -q '^== .* 0 failed' $T/out; exit
else
	[ "$(id -u)" = 0 ] || { echo "run as root"; exit 1; }
	T=$(mktemp -d /var/tmp/hfsplus-forks.XXXXXX) || exit 1; DEV=$T/img M=$T/m; mkdir $M
	trap 'mountpoint -q $M && umount $M; rm -r "${T:?}"' EXIT
	xz -dc "$HERE/hfsplus-forks/mac.img.xz" > $DEV
fi
mount -t hfsplus $([ -b $DEV ] || echo -o loop) $DEV $M || { echo "FAIL  no mount"; exit 1; }
grep -q " $M .*rw" /proc/mounts || mount -o remount,rw,force $M
python3 - $M <<'P'
import errno, os, sys
m, bad, ok = sys.argv[1], 0, 0
def check(what, good, saw=""):
    global ok, bad
    ok, bad = ok + bool(good), bad + (not good)
    print("PASS " if good else "FAIL ", what, "" if good else saw)
def names(f): return sorted(n.removeprefix("osx.com.apple.") for n in os.listxattr(m + "/" + f))
def tried(f, *a):
    try: return f(*a)
    except OSError as e: return errno.errorcode[e.errno]
import ctypes
c = ctypes.CDLL(None, use_errno=True)
def size(f, name="osx.com.apple.ResourceFork", room=0):
    r = c.getxattr((m + "/" + f).encode(), name.encode(), ctypes.create_string_buffer(room) if room else None, room)
    return r if r >= 0 else errno.errorcode[ctypes.get_errno()]
I, F = "FinderInfo", "ResourceFork"
want = {"plain": [I], "typed": [I], "forked": [I, F], "big": [I, F], "suitcase": [I, F], "both": [I, F, "quarantine"],
        "linked": [I, F, "quarantine"], "quarantined": [I, "quarantine"], "compressed": [I, F, "decmpfs"], "flagged": [I], "folder": [I], "folder/f": [I]}
for f, w in want.items():
    n = tried(names, f)
    check(f"{f}: lists {', '.join(w)}", n == w, n)
for f, w in {"forked": 16, "both": 16, "linked": 16, "suitcase": 16, "big": 300000, "plain": "ENODATA", "typed": "ENODATA", "folder": "ENODATA"}.items():
    check(f"{f}: a fork of {w}", size(f) == w, size(f))
check("a fork's contents can't be read as an attribute", size("forked", room=100) == "ENOTSUP", size("forked", room=100))
check("Finder info is read by the name listed", os.getxattr(m + "/typed", "osx.com.apple.FinderInfo")[:8] == b"TEXTttxt")
d = os.getxattr(m + "/compressed", "osx.com.apple.decmpfs")
check("a compressed file can be told by its decmpfs", os.stat(m + "/compressed").st_size == 0 and d[:4] == b"fpmc" and int.from_bytes(d[8:16], "little") == 80000, d)
def listed(f, room):
    r = c.listxattr((m + "/" + f).encode(), ctypes.create_string_buffer(room), room)
    return r if r >= 0 else errno.errorcode[ctypes.get_errno()]
whole = c.listxattr((m + "/both").encode(), None, 0)
check("the list fits just what it says, and no less", listed("both", whole) == whole and all(listed("both", n) == "ERANGE" for n in range(1, whole)), whole)
n = "osx.com.apple.ResourceFork"
for what, f, on in ("set on a file without", "plain", 0), ("set on a file with one", "forked", 0), ("removed", "forked", 1):
    r = tried(os.removexattr, m + "/" + f, n) if on else tried(os.setxattr, m + "/" + f, n, b"x")
    check(f"a fork can't be {what}", r == "ENOTSUP", r)
os.setxattr(m + "/plain", "osx.com.apple.test", b"x")
check("other attributes can still be set and listed", "test" in names("plain") and os.getxattr(m + "/plain", "osx.com.apple.test") == b"x", names("plain"))
check("and the forks are all still there", size("forked") == 16 and size("big") == 300000)
print(f"== {ok} passed, {bad} failed")
P
r=$?
umount $M
[ "${1:-}" != --inside ] || { sync; echo o > /proc/sysrq-trigger; sleep 9; }
exit $r
